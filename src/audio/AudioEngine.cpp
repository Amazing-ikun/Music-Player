// SPDX-License-Identifier: GPL-3.0-only
// ============================================
// AudioEngine 实现 (miniaudio + Signalsmith Stretch)
// ============================================
// 架构:
//  - 持久工作线程: 解码 -> (倍速 != 1 时 Signalsmith Stretch) -> 重采样到 48kHz
//    -> 写入有界 PCM 环形缓冲 (含媒体时间元数据)。
//  - 音频回调线程: 只消费环形缓冲, 做音量/平衡/淡入淡出叠加并推进播放位置;
//    不做文件 I/O、不加锁、不等待。
//  - 操作代次 + 会话序号: 回调投递 WM_USER_SONG_END / WM_APP_FADE_DONE 时携带
//    当前会话与代次, 主线程据此丢弃过期的异步事件。
// ============================================
#include "AudioEngine.h"
#include "AudioResampler.h"
#include "LoudnessAnalyzer.h"
#include "MetadataParser.h"
#include "TextFile.h"

#include "miniaudio.h"
#include "signalsmith-stretch.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr uint32_t kDeviceRate = 48000;
constexpr uint32_t kOutChannels = 2;
constexpr uint32_t kRingFrames = kDeviceRate * 3 / 4;  // 750 ms of decoded audio
constexpr uint32_t kMetaSlots = 256;
constexpr uint32_t kMaxEmitChunk = 4096;
constexpr uint32_t kDecodeChunkFrames = 2048;
constexpr uint32_t kResampleOutChunk = 2048;
constexpr uint32_t kFadeSlots = 32;

inline uint32_t NextNonZero(uint32_t v) {
    ++v;
    if (v == 0) v = 1;
    return v;
}

inline uint32_t ClampFadeMode(uint32_t m) {
    return m <= 2 ? m : 0;
}

// 最终输出安全处理：非有限值 (NaN/Inf) 归零，有限值裁剪到满幅 ±1。
// 限幅位于音量/响度平衡/淡变之后，避免在增益前破坏浮点峰值。
inline float FinalizeOutputSample(float v) {
    if (!std::isfinite(v)) return 0.0f;
    return std::clamp(v, -1.0f, 1.0f);
}

enum FadeMode : uint32_t {
    FadeNone = 0,
    FadeIn = 1,
    FadeOut = 2,
    FadeOutDone = 3,   // 仅消费端内部状态
};

struct ChunkMeta {
    uint32_t frames = 0;
    double mediaStart = 0.0;
    double mediaEnd = 0.0;
};

struct FadeCmdSlot {
    uint32_t mode = FadeNone;
    uint32_t frames = 0;
};

struct DecoderProbe {
    uint32_t sampleRate = 0;
    uint32_t nativeChannels = 0;
    uint32_t decoderChannels = 2;
    uint64_t totalFrames = 0;
};

double MeasureLoudnessLUFS(const std::wstring& filePath);

std::wstring WidenAscii(const char* s) {
    if (!s) return L"";
    std::wstring out;
    for (; *s; ++s) out.push_back((wchar_t)(unsigned char)*s);
    return out;
}

}  // namespace

struct AudioEngine::Impl {
    // ---- 配置 / 对外状态 ----
    bool m_initialized = false;
    bool m_offline = false;
    std::atomic<bool> m_quitting{false};

    std::atomic<HWND> m_notifyHwnd{nullptr};
    std::atomic<UINT> m_notifyMsg{0};
    std::atomic<HWND> m_fadeHwnd{nullptr};
    std::atomic<UINT> m_fadeMsg{0};

    std::atomic<uint32_t> m_session{0};
    std::atomic<uint32_t> m_generation{0};
    std::atomic<bool> m_loaded{false};
    std::atomic<bool> m_wantPlay{false};     // 回调是否消费音频
    std::atomic<bool> m_intentPlay{false};   // 主线程的播放意图 (含设备丢失期间)
    std::atomic<bool> m_playing{false};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_fading{false};
    std::atomic<bool> m_balanceEnabled{false};
    std::atomic<int> m_volume{80};
    std::atomic<float> m_songGain{1.0f};
    std::atomic<double> m_speed{1.0};
    std::atomic<double> m_positionSec{0.0};
    std::atomic<double> m_renderedMediaSec{0.0};
    std::atomic<double> m_lengthSec{0.0};
    std::atomic<uint32_t> m_srcRate{44100};
    std::atomic<uint64_t> m_totalSourceFrames{0};

    ULONGLONG m_fadeDeadline = 0;   // 主线程
    AudioError m_error = AudioError::Success;
    std::wstring m_errorDetail;

    mutable std::mutex m_pathMutex;
    std::wstring m_currentPath;     // 受 m_pathMutex 保护

    LoudnessCache m_loudnessCache;
    std::mutex m_loudnessMutex;

    // ---- 音频设备 ----
    ma_device m_device{};
    bool m_deviceInited = false;
    bool m_deviceStarted = false;
    std::atomic<bool> m_deviceLost{false};
    ULONGLONG m_lastDeviceRetry = 0;

    // ---- 工作线程与命令 ----
    std::thread m_worker;
    std::atomic<bool> m_quit{false};
    HANDLE m_cmdEvent = nullptr;
    HANDLE m_spaceEvent = nullptr;
    mutable std::mutex m_cmdMutex;
    std::atomic<uint64_t> m_streamEpoch{1};
    struct WorkerCmd {
        uint64_t epoch = 0;
        bool loaded = false;
        std::wstring path;
        double speed = 1.0;
        double seekSec = 0.0;
    } m_cmd;

    // ---- PCM 环形缓冲 + 元数据 ----
    std::vector<float> m_ring;
    ChunkMeta m_meta[kMetaSlots];
    std::atomic<uint64_t> m_writePos{0};
    std::atomic<uint64_t> m_metaWrite{0};
    std::atomic<uint64_t> m_readPos{0};
    std::atomic<uint64_t> m_metaRead{0};
    std::atomic<uint64_t> m_flushAck{0};
    std::atomic<uint64_t> m_sourceEndedEpoch{0};
    std::atomic<uint64_t> m_underrunFrames{0};

    // ---- 淡入淡出命令 (主线程写, 回调读) ----
    FadeCmdSlot m_fadeSlots[kFadeSlots];
    std::atomic<uint32_t> m_fadeCmdId{0};

    // ---- 消费端状态 (仅在音频回调/离线渲染线程访问) ----
    uint64_t m_consumerEpoch = 0;
    uint64_t m_consumerRead = 0;
    uint64_t m_consumerMetaRead = 0;
    ChunkMeta m_curMeta{};
    uint32_t m_curRemain = 0;
    uint32_t m_curTotal = 0;
    double m_lastConsumedPos = 0.0;
    uint32_t m_fadeSeenId = 0;
    uint32_t m_fadeLocalMode = FadeNone;
    uint32_t m_fadeDurationFrames = 0;
    uint32_t m_fadeFramesDone = 0;
    bool m_fadeDonePosted = false;
    uint32_t m_endPostedSession = 0;
    uint32_t m_endPostedGeneration = 0;

    // ---- 工作线程局部状态 ----
    struct WorkerState {
        ma_decoder decoder{};
        bool decoderOpen = false;
        uint32_t srcRate = 44100;
        uint64_t totalFrames = 0;
        uint64_t epoch = 0;
        double speed = 1.0;
        double mediaBase = 0.0;
        uint64_t outProduced = 0;

        AudioResampler resampler;
        std::unique_ptr<signalsmith::stretch::SignalsmithStretch<float>> stretch;
        uint32_t stretchRate = 0;
        double stretchOutRem = 0.0;
        int64_t stretchSkip = 0;           // 需要丢弃的输出帧 (预卷 + 短曲前导静音)
        std::vector<float> pendingInput;   // 凑不够 1 个输出帧的尾部输入
        std::vector<float> planarA;        // Signalsmith 输入左
        std::vector<float> planarB;        // Signalsmith 输入右
        std::vector<float> stretchOutA;    // Signalsmith 输出左
        std::vector<float> stretchOutB;    // Signalsmith 输出右
        std::vector<float> stretchOut;     // 交错输出 (送入重采样器)
        std::vector<float> resampleOut;    // 交错输出
    } ws;

    // ================= 音频设备回调 =================
    static void DataCallbackProc(ma_device* pDevice, void* pOutput,
                                 const void* /*pInput*/, ma_uint32 frameCount) {
        if (!pDevice || !pOutput) return;
        auto* self = static_cast<Impl*>(pDevice->pUserData);
        if (!self) {
            std::memset(pOutput, 0, (size_t)frameCount * kOutChannels * sizeof(float));
            return;
        }
        self->ConsumeAudio(static_cast<float*>(pOutput), frameCount);
    }

    static void NotificationProc(const ma_device_notification* pNotification) {
        if (!pNotification || !pNotification->pDevice) return;
        auto* self = static_cast<Impl*>(pNotification->pDevice->pUserData);
        if (!self) return;
        if (self->m_quitting.load(std::memory_order_acquire)) return;
        switch (pNotification->type) {
            case ma_device_notification_type_stopped:
            case ma_device_notification_type_interruption_began:
                self->m_deviceLost.store(true, std::memory_order_release);
                break;
            case ma_device_notification_type_interruption_ended:
            case ma_device_notification_type_rerouted:
                self->m_deviceLost.store(false, std::memory_order_release);
                break;
            default:
                break;
        }
    }

    // ================= 消费端 (音频回调) =================
    void ProcessFadeCommand() {
        uint32_t id = m_fadeCmdId.load(std::memory_order_acquire);
        if (id == m_fadeSeenId) return;
        m_fadeSeenId = id;
        FadeCmdSlot slot = m_fadeSlots[id % kFadeSlots];
        uint32_t mode = ClampFadeMode(slot.mode);
        m_fadeLocalMode = mode;
        m_fadeDurationFrames = slot.frames;
        m_fadeFramesDone = 0;
        m_fadeDonePosted = false;
    }

    void PostFadeDone() {
        if (m_fadeDonePosted) return;
        m_fadeDonePosted = true;
        uint32_t sess = m_session.load(std::memory_order_acquire);
        uint32_t gen = m_generation.load(std::memory_order_acquire);
        HWND hwnd = m_fadeHwnd.load(std::memory_order_acquire);
        UINT msg = m_fadeMsg.load(std::memory_order_acquire);
        if (hwnd && msg) {
            PostMessageW(hwnd, msg, (WPARAM)sess, (LPARAM)gen);
        }
    }

    void PostSongEnd(uint32_t sess, uint32_t gen) {
        if (m_endPostedSession == sess && m_endPostedGeneration == gen) return;
        m_endPostedSession = sess;
        m_endPostedGeneration = gen;
        HWND hwnd = m_notifyHwnd.load(std::memory_order_acquire);
        UINT msg = m_notifyMsg.load(std::memory_order_acquire);
        if (hwnd && msg) {
            PostMessageW(hwnd, msg, (WPARAM)sess, (LPARAM)gen);
        }
    }

    void ConsumeAudio(float* out, uint32_t frameCount) {
        if (!out || frameCount == 0) return;
        std::memset(out, 0, (size_t)frameCount * kOutChannels * sizeof(float));

        // 1) 流代次变化: 丢弃旧缓冲并确认, 避免新旧音频/位置混杂
        uint64_t epoch = m_streamEpoch.load(std::memory_order_acquire);
        if (epoch != m_consumerEpoch) {
            m_consumerRead = m_writePos.load(std::memory_order_acquire);
            m_readPos.store(m_consumerRead, std::memory_order_release);
            m_consumerMetaRead = m_metaWrite.load(std::memory_order_acquire);
            m_metaRead.store(m_consumerMetaRead, std::memory_order_release);
            m_curRemain = 0;
            m_curTotal = 0;
            m_curMeta = ChunkMeta{};
            m_endPostedSession = 0;
            m_endPostedGeneration = 0;
            m_consumerEpoch = epoch;
            m_flushAck.store(epoch, std::memory_order_release);
            if (m_spaceEvent) SetEvent(m_spaceEvent);
            ProcessFadeCommand();
            return;   // 本轮输出静音; 工作线程看到确认后写入新流
        }

        ProcessFadeCommand();

        if (!m_loaded.load(std::memory_order_acquire) ||
            !m_wantPlay.load(std::memory_order_acquire)) {
            return;
        }
        if (m_fadeLocalMode == FadeOutDone) return;

        // 0ms 淡出直接完成
        if (m_fadeLocalMode == FadeOut && m_fadeDurationFrames == 0) {
            m_fadeLocalMode = FadeOutDone;
            PostFadeDone();
            m_wantPlay.store(false, std::memory_order_release);
            return;
        }

        const float baseGain = (float)(m_volume.load(std::memory_order_relaxed) / 100.0) *
                               m_songGain.load(std::memory_order_relaxed);
        uint32_t outIndex = 0;
        uint64_t consumed = 0;
        bool hasPosition = false;
        double pos = m_lastConsumedPos;
        double rendered = 0.0;

        while (outIndex < frameCount) {
            if (m_fadeLocalMode == FadeOutDone) break;

            if (m_curRemain == 0) {
                uint64_t metaW = m_metaWrite.load(std::memory_order_acquire);
                if (m_consumerMetaRead < metaW) {
                    m_curMeta = m_meta[m_consumerMetaRead % kMetaSlots];
                    m_curRemain = m_curMeta.frames;
                    m_curTotal = m_curMeta.frames;
                    if (m_curRemain == 0) {
                        ++m_consumerMetaRead;
                        m_metaRead.store(m_consumerMetaRead, std::memory_order_release);
                        continue;
                    }
                } else {
                    // 缓冲空: 源已结束则投递结束事件, 否则记为欠载静音 (不推进位置)
                    if (m_sourceEndedEpoch.load(std::memory_order_acquire) == epoch) {
                        uint32_t sess = m_session.load(std::memory_order_acquire);
                        uint32_t gen = m_generation.load(std::memory_order_acquire);
                        if (sess != 0 && gen != 0) PostSongEnd(sess, gen);
                    } else {
                        m_underrunFrames.fetch_add(frameCount - outIndex, std::memory_order_relaxed);
                    }
                    break;
                }
            }

            uint64_t writePos = m_writePos.load(std::memory_order_acquire);
            uint64_t avail = writePos > m_consumerRead ? writePos - m_consumerRead : 0;
            if (avail == 0) {
                m_underrunFrames.fetch_add(frameCount - outIndex, std::memory_order_relaxed);
                break;
            }

            uint32_t n = std::min<uint32_t>(frameCount - outIndex, m_curRemain);
            n = (uint32_t)std::min<uint64_t>(n, avail);
            if (n == 0) break;

            const auto remainingBefore = m_curRemain;
            for (uint32_t i = 0; i < n; ++i) {
                if (m_fadeLocalMode == FadeOutDone) break;

                double fadeGain = 1.0;
                if (m_fadeLocalMode == FadeIn) {
                    if (m_fadeDurationFrames > 0) {
                        uint32_t done = m_fadeFramesDone;
                        fadeGain = std::min(1.0, (double)(done + 1) / (double)m_fadeDurationFrames);
                        ++m_fadeFramesDone;
                        if (m_fadeFramesDone >= m_fadeDurationFrames) {
                            m_fadeLocalMode = FadeNone;
                            m_fadeFramesDone = 0;
                        }
                    } else {
                        m_fadeLocalMode = FadeNone;
                    }
                } else if (m_fadeLocalMode == FadeOut) {
                    if (m_fadeDurationFrames > 0) {
                        uint32_t done = m_fadeFramesDone;
                        fadeGain = 1.0 - (double)done / (double)m_fadeDurationFrames;
                        if (fadeGain < 0.0) fadeGain = 0.0;
                        ++m_fadeFramesDone;
                        if (m_fadeFramesDone >= m_fadeDurationFrames) {
                            m_fadeLocalMode = FadeOutDone;
                            PostFadeDone();
                            m_wantPlay.store(false, std::memory_order_release);
                        }
                    } else {
                        m_fadeLocalMode = FadeOutDone;
                        PostFadeDone();
                        m_wantPlay.store(false, std::memory_order_release);
                        break;
                    }
                }

                uint64_t ridx = (m_consumerRead % kRingFrames) * 2;
                float l = m_ring[ridx];
                float r = m_ring[ridx + 1];
                float g = (float)(baseGain * fadeGain);
                if (!std::isfinite(g)) g = 0.0f;
                l *= g;
                r *= g;
                l = FinalizeOutputSample(l);
                r = FinalizeOutputSample(r);
                out[(size_t)outIndex * 2] = l;
                out[(size_t)outIndex * 2 + 1] = r;
                ++outIndex;
                ++consumed;
                ++m_consumerRead;
                --m_curRemain;
                if (m_fadeLocalMode == FadeOutDone) break;
            }

            // Each buffer describes its source timeline even across speed changes.
            rendered += (m_curMeta.mediaEnd - m_curMeta.mediaStart) *
                        (remainingBefore - m_curRemain) / m_curTotal;
            if (m_curRemain == 0) {
                m_lastConsumedPos = m_curMeta.mediaEnd;
                pos = m_curMeta.mediaEnd;
                hasPosition = true;
                ++m_consumerMetaRead;
                m_metaRead.store(m_consumerMetaRead, std::memory_order_release);
            } else {
                double frac = (double)(m_curTotal - m_curRemain) / (double)m_curTotal;
                pos = m_curMeta.mediaStart + (m_curMeta.mediaEnd - m_curMeta.mediaStart) * frac;
                hasPosition = true;
            }
            if (m_fadeLocalMode == FadeOutDone) break;
        }

        m_readPos.store(m_consumerRead, std::memory_order_release);
        if (consumed > 0) {
            // Single writer (audio callback), UI reads a snapshot.
            m_renderedMediaSec.store(m_renderedMediaSec.load(std::memory_order_relaxed) + rendered,
                                     std::memory_order_relaxed);
            if (hasPosition) {
                m_lastConsumedPos = pos;
                m_positionSec.store(pos, std::memory_order_release);
            }
            if (m_spaceEvent) SetEvent(m_spaceEvent);
        }
    }

    // ================= 工作线程 =================
    bool IsEpochCancelled(const WorkerState& /*w*/, uint64_t epoch) const {
        return m_quit.load(std::memory_order_acquire) ||
               m_streamEpoch.load(std::memory_order_acquire) != epoch;
    }

    bool OpenDecoder(WorkerState& w, const std::wstring& path) {
        ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, kOutChannels, 0);
        if (ma_decoder_init_file_w(path.c_str(), &cfg, &w.decoder) != MA_SUCCESS) {
            w.decoderOpen = false;
            return false;
        }
        w.decoderOpen = true;
        ma_format fmt = ma_format_unknown;
        ma_uint32 ch = 0, sr = 0;
        if (ma_decoder_get_data_format(&w.decoder, &fmt, &ch, &sr, nullptr, 0) != MA_SUCCESS || sr == 0) {
            ma_decoder_uninit(&w.decoder);
            w.decoderOpen = false;
            return false;
        }
        w.srcRate = sr;
        ma_uint64 len = 0;
        if (ma_decoder_get_length_in_pcm_frames(&w.decoder, &len) != MA_SUCCESS) len = 0;
        w.totalFrames = len;
        w.resampler.Configure(w.srcRate, kDeviceRate, kOutChannels);
        w.outProduced = 0;
        return true;
    }

    void ReleaseWorker(WorkerState& w) {
        if (w.decoderOpen) {
            ma_decoder_uninit(&w.decoder);
            w.decoderOpen = false;
        }
        w.stretch.reset();
        w.stretchRate = 0;
        w.pendingInput.clear();
    }

    bool SeekDecoder(WorkerState& w, uint64_t frame) {
        if (frame == 0) return true;
        if (w.totalFrames > 0 && frame >= w.totalFrames) return true;
        return ma_decoder_seek_to_pcm_frame(&w.decoder, frame) == MA_SUCCESS;
    }

    bool WaitForFlushAck(uint64_t epoch) {
        if (m_flushAck.load(std::memory_order_acquire) == epoch) return true;
        HANDLE handles[2] = { m_cmdEvent, m_spaceEvent };
        while (!m_quit.load(std::memory_order_acquire) &&
               m_streamEpoch.load(std::memory_order_acquire) == epoch) {
            if (m_flushAck.load(std::memory_order_acquire) == epoch) return true;
            DWORD r = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (r == WAIT_FAILED) return false;
        }
        return m_flushAck.load(std::memory_order_acquire) == epoch;
    }

    bool EmitFrames(WorkerState& /*w*/, uint64_t epoch,
                    const float* interleaved, uint32_t frames,
                    double mediaStart, double mediaEnd) {
        if (frames == 0) return true;
        if (!WaitForFlushAck(epoch)) return false;
        uint32_t offset = 0;
        while (offset < frames) {
            if (m_quit.load(std::memory_order_acquire) ||
                m_streamEpoch.load(std::memory_order_acquire) != epoch) return false;

            uint64_t read = m_readPos.load(std::memory_order_acquire);
            uint64_t writePos = m_writePos.load(std::memory_order_relaxed);
            uint64_t used = writePos >= read ? writePos - read : 0;
            if (used > kRingFrames) used = kRingFrames;
            uint64_t freeFrames = kRingFrames - used;

            uint64_t metaRead = m_metaRead.load(std::memory_order_acquire);
            uint64_t metaWrite = m_metaWrite.load(std::memory_order_relaxed);
            uint64_t metaUsed = metaWrite >= metaRead ? metaWrite - metaRead : 0;
            if (metaUsed > kMetaSlots) metaUsed = kMetaSlots;
            uint64_t freeMeta = kMetaSlots - metaUsed;

            if (freeFrames == 0 || freeMeta == 0) {
                HANDLE handles[2] = { m_cmdEvent, m_spaceEvent };
                WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                continue;
            }

            uint32_t take = (uint32_t)std::min<uint64_t>(frames - offset, freeFrames);
            take = std::min<uint32_t>(take, kMaxEmitChunk);

            for (uint32_t i = 0; i < take; ++i) {
                uint64_t dstIndex = ((writePos + i) % kRingFrames) * 2;
                const float* src = interleaved + (size_t)(offset + i) * 2;
                m_ring[dstIndex] = src[0];
                m_ring[dstIndex + 1] = src[1];
            }

            ChunkMeta meta;
            meta.frames = take;
            meta.mediaStart = mediaStart + (mediaEnd - mediaStart) * ((double)offset / (double)frames);
            meta.mediaEnd = mediaStart + (mediaEnd - mediaStart) * ((double)(offset + take) / (double)frames);
            m_meta[metaWrite % kMetaSlots] = meta;

            m_writePos.store(writePos + take, std::memory_order_release);
            m_metaWrite.store(metaWrite + 1, std::memory_order_release);
            offset += take;
        }
        return true;
    }

    void DrainResampler(WorkerState& w, uint64_t epoch, bool inputEnded, bool& ok) {
        ok = true;
        if (w.resampleOut.size() < (size_t)kResampleOutChunk * kOutChannels)
            w.resampleOut.resize((size_t)kResampleOutChunk * kOutChannels);
        for (;;) {
            if (IsEpochCancelled(w, epoch)) { ok = false; return; }
            uint32_t produced = w.resampler.Process(w.resampleOut.data(), kResampleOutChunk, inputEnded);
            if (produced == 0) break;
            double t0 = w.mediaBase + (double)w.outProduced * w.speed / (double)kDeviceRate;
            double t1 = w.mediaBase + (double)(w.outProduced + produced) * w.speed / (double)kDeviceRate;
            double len = m_lengthSec.load(std::memory_order_acquire);
            if (len > 0.0) {
                if (t0 > len) t0 = len;
                if (t1 > len) t1 = len;
            }
            if (!EmitFrames(w, epoch, w.resampleOut.data(), produced, t0, t1)) {
                ok = false;
                return;
            }
            w.outProduced += produced;
        }
    }

    bool EnsureStretch(WorkerState& w, uint32_t srcRate) {
        if (!w.stretch || w.stretchRate != srcRate) {
            w.stretch = std::make_unique<signalsmith::stretch::SignalsmithStretch<float>>();
            w.stretch->presetDefault((int)kOutChannels, (float)srcRate);
            w.stretch->setTransposeSemitones(0);
            w.stretchRate = srcRate;
        }
        w.stretch->reset();
        return true;
    }

    // 处理一段 Stretch 输出: 丢弃开头预卷/前导静音, 其余送入重采样器
    void HandleStretchOutput(WorkerState& w, uint64_t epoch,
                             const float* planar0, const float* planar1,
                             int outFrames, bool& ok) {
        ok = true;
        if (outFrames <= 0) return;
        int start = 0;
        if (w.stretchSkip > 0) {
            int64_t skip = std::min<int64_t>(w.stretchSkip, outFrames);
            start = (int)skip;
            w.stretchSkip -= skip;
        }
        int n = outFrames - start;
        if (n <= 0) return;
        w.stretchOut.resize((size_t)n * kOutChannels);
        for (int i = 0; i < n; ++i) {
            w.stretchOut[(size_t)i * 2] = planar0[start + i];
            w.stretchOut[(size_t)i * 2 + 1] = planar1[start + i];
        }
        w.resampler.Push(w.stretchOut.data(), (uint32_t)n);
        DrainResampler(w, epoch, false, ok);
    }

    // 调用 Signalsmith process 并处理输出 (输入/输出平面缓冲由调用方准备)
    bool RunStretchProcess(WorkerState& w, uint64_t epoch,
                           int inFrames, int outFrames, bool& ok) {
        if (w.stretchOutA.size() < (size_t)outFrames) w.stretchOutA.resize(outFrames);
        if (w.stretchOutB.size() < (size_t)outFrames) w.stretchOutB.resize(outFrames);
        float* inCh[2] = { w.planarA.data(), w.planarB.data() };
        float* outCh[2] = { w.stretchOutA.data(), w.stretchOutB.data() };
        w.stretch->process(inCh, inFrames, outCh, outFrames);
        HandleStretchOutput(w, epoch, w.stretchOutA.data(), w.stretchOutB.data(), outFrames, ok);
        return ok && !IsEpochCancelled(w, epoch);
    }

    // 向 Stretch 送入输入并取回对应输出 (按累积比例计算输出帧数)
    bool FeedStretch(WorkerState& w, uint64_t epoch, double speed,
                     const float* interleaved, int inFrames, bool& ok) {
        ok = true;
        if (inFrames <= 0) return true;
        if (IsEpochCancelled(w, epoch)) { ok = false; return false; }

        double want = (double)inFrames / speed + w.stretchOutRem;
        int outFrames = (int)std::floor(want);
        if (outFrames <= 0) {
            // 极短尾块: 暂存, 与尾部静音合并送入; 此时不推进比例余数, 避免重复计数
            size_t old = w.pendingInput.size();
            w.pendingInput.resize(old + (size_t)inFrames * kOutChannels);
            std::memcpy(w.pendingInput.data() + old, interleaved,
                        (size_t)inFrames * kOutChannels * sizeof(float));
            return true;
        }
        w.stretchOutRem = want - outFrames;
        if (w.planarA.size() < (size_t)inFrames) w.planarA.resize(inFrames);
        if (w.planarB.size() < (size_t)inFrames) w.planarB.resize(inFrames);
        for (int i = 0; i < inFrames; ++i) {
            w.planarA[i] = interleaved[(size_t)i * 2];
            w.planarB[i] = interleaved[(size_t)i * 2 + 1];
        }
        return RunStretchProcess(w, epoch, inFrames, outFrames, ok);
    }

    // 送入 inLat 帧尾部静音 (可包含 pending 输入帧)
    bool FeedTailZeros(WorkerState& w, uint64_t epoch, double speed,
                       int zerosFrames, bool& ok) {
        ok = true;
        int zerosRemaining = zerosFrames;
        while (zerosRemaining > 0) {
            if (IsEpochCancelled(w, epoch)) { ok = false; return false; }
            size_t pendingFrames = w.pendingInput.size() / kOutChannels;
            int zChunk = std::min(zerosRemaining, 2048);
            if (speed < 1.0) zChunk = std::min(zerosRemaining, std::max(64, (int)(4096 * speed)));
            int totalIn = (int)pendingFrames + zChunk;
            double want = (double)totalIn / speed + w.stretchOutRem;
            int outFrames = (int)std::floor(want);
            if (outFrames <= 0) {
                // 保证至少产生输出: 将 pending/静音暂存, 再从剩余静音取更多
                size_t old = w.pendingInput.size();
                w.pendingInput.resize(old + (size_t)zChunk * kOutChannels, 0.0f);
                zerosRemaining -= zChunk;
                if (zerosRemaining <= 0) {
                    // 仍不足: 继续把剩余 0 也算入; 理论上 inLat 足够大不会走到
                    ok = true;
                    break;
                }
                continue;
            }
            w.stretchOutRem = want - outFrames;
            if (w.planarA.size() < (size_t)totalIn) w.planarA.resize(totalIn);
            if (w.planarB.size() < (size_t)totalIn) w.planarB.resize(totalIn);
            if (pendingFrames > 0) {
                for (size_t i = 0; i < pendingFrames; ++i) {
                    w.planarA[i] = w.pendingInput[i * 2];
                    w.planarB[i] = w.pendingInput[i * 2 + 1];
                }
                w.pendingInput.clear();
            }
            for (int i = (int)pendingFrames; i < totalIn; ++i) {
                w.planarA[i] = 0.0f;
                w.planarB[i] = 0.0f;
            }
            zerosRemaining -= zChunk;
            if (!RunStretchProcess(w, epoch, totalIn, outFrames, ok)) return false;
        }
        return ok && !IsEpochCancelled(w, epoch);
    }

    bool FlushStretch(WorkerState& w, uint64_t epoch, int outLat, double speed, bool& ok) {
        ok = true;
        int flushN = outLat;
        if (flushN > 0) {
            if (w.stretchOutA.size() < (size_t)flushN) w.stretchOutA.resize(flushN);
            if (w.stretchOutB.size() < (size_t)flushN) w.stretchOutB.resize(flushN);
            float* outCh[2] = { w.stretchOutA.data(), w.stretchOutB.data() };
            w.stretch->flush(outCh, flushN, speed);
            HandleStretchOutput(w, epoch, w.stretchOutA.data(), w.stretchOutB.data(), flushN, ok);
            if (!ok) return false;
        }
        DrainResampler(w, epoch, true, ok);
        return ok;
    }

    bool RunStretchShort(WorkerState& w, uint64_t epoch, uint64_t startFrame,
                         uint32_t sourceFrames, double speed) {
        if (!EnsureStretch(w, w.srcRate)) return false;
        int inLat = w.stretch->inputLatency();
        int outLat = w.stretch->outputLatency();
        if (sourceFrames == 0) return true;
        if (!SeekDecoder(w, startFrame)) return true;

        std::vector<float> src((size_t)sourceFrames * kOutChannels, 0.0f);
        uint32_t gotTotal = 0;
        while (gotTotal < sourceFrames) {
            if (IsEpochCancelled(w, epoch)) return false;
            ma_uint64 got = 0;
            ma_result rr = ma_decoder_read_pcm_frames(&w.decoder,
                src.data() + (size_t)gotTotal * kOutChannels,
                sourceFrames - gotTotal, &got);
            if (got == 0 || (rr != MA_SUCCESS && rr != MA_AT_END)) break;
            gotTotal += (uint32_t)got;
        }
        if (gotTotal == 0) return true;

        int pre = std::max(0, inLat - (int)gotTotal);
        int total = pre + (int)gotTotal;   // == inLat
        std::vector<float> input((size_t)total * kOutChannels, 0.0f);
        std::memcpy(input.data() + (size_t)pre * kOutChannels, src.data(),
                    (size_t)gotTotal * kOutChannels * sizeof(float));
        if (w.planarA.size() < (size_t)total) w.planarA.resize(total);
        if (w.planarB.size() < (size_t)total) w.planarB.resize(total);
        for (int i = 0; i < total; ++i) {
            w.planarA[i] = input[(size_t)i * 2];
            w.planarB[i] = input[(size_t)i * 2 + 1];
        }
        float* inCh[2] = { w.planarA.data(), w.planarB.data() };
        w.stretch->seek(inCh, total, speed);

        w.mediaBase = (double)startFrame / (double)w.srcRate;
        w.speed = speed;
        w.resampler.Reset();
        w.resampler.Configure(w.srcRate, kDeviceRate, kOutChannels);
        w.outProduced = 0;
        w.stretchOutRem = 0.0;
        w.pendingInput.clear();
        w.stretchSkip = (int64_t)outLat + (int64_t)std::llround((double)pre / speed);

        bool ok = true;
        if (!FeedTailZeros(w, epoch, speed, inLat, ok)) return false;
        if (!FlushStretch(w, epoch, outLat, speed, ok)) return false;
        return ok;
    }

    bool RunStretchStreaming(WorkerState& w, uint64_t epoch, uint64_t startFrame, double speed) {
        if (!EnsureStretch(w, w.srcRate)) return false;
        int inLat = w.stretch->inputLatency();
        int outLat = w.stretch->outputLatency();

        uint64_t remaining = 0;
        bool known = w.totalFrames > 0;
        if (known) remaining = (startFrame < w.totalFrames) ? (w.totalFrames - startFrame) : 0;

        if (known && remaining < (uint64_t)inLat) {
            return RunStretchShort(w, epoch, startFrame, (uint32_t)remaining, speed);
        }
        if (known && remaining == 0) return true;
        if (!SeekDecoder(w, startFrame)) return true;

        // 读取预卷 inLat 帧; 实际不足时走补零/短曲路径
        std::vector<float> pre((size_t)inLat * kOutChannels, 0.0f);
        uint32_t preGot = 0;
        while (preGot < (uint32_t)inLat) {
            if (IsEpochCancelled(w, epoch)) return false;
            ma_uint64 got = 0;
            ma_result rr = ma_decoder_read_pcm_frames(&w.decoder,
                pre.data() + (size_t)preGot * kOutChannels,
                (uint32_t)inLat - preGot, &got);
            if (got > 0) preGot += (uint32_t)got;
            if (got == 0 || rr == MA_AT_END) break;
            if (rr != MA_SUCCESS) break;
        }

        if (preGot < (uint32_t)inLat) {
            int prePad = inLat - (int)preGot;
            std::vector<float> input((size_t)inLat * kOutChannels, 0.0f);
            if (preGot > 0) {
                std::memcpy(input.data() + (size_t)prePad * kOutChannels, pre.data(),
                            (size_t)preGot * kOutChannels * sizeof(float));
            }
            if (w.planarA.size() < (size_t)inLat) w.planarA.resize(inLat);
            if (w.planarB.size() < (size_t)inLat) w.planarB.resize(inLat);
            for (int i = 0; i < inLat; ++i) {
                w.planarA[i] = input[(size_t)i * 2];
                w.planarB[i] = input[(size_t)i * 2 + 1];
            }
            float* inCh[2] = { w.planarA.data(), w.planarB.data() };
            w.stretch->seek(inCh, inLat, speed);

            w.mediaBase = (double)startFrame / (double)w.srcRate;
            w.speed = speed;
            w.resampler.Reset();
            w.resampler.Configure(w.srcRate, kDeviceRate, kOutChannels);
            w.outProduced = 0;
            w.stretchOutRem = 0.0;
            w.pendingInput.clear();
            w.stretchSkip = (int64_t)outLat + (int64_t)std::llround((double)prePad / speed);

            bool ok = true;
            if (!FeedTailZeros(w, epoch, speed, inLat, ok)) return false;
            if (!FlushStretch(w, epoch, outLat, speed, ok)) return false;
            return ok;
        }

        // 预卷 seek
        if (w.planarA.size() < (size_t)inLat) w.planarA.resize(inLat);
        if (w.planarB.size() < (size_t)inLat) w.planarB.resize(inLat);
        for (int i = 0; i < inLat; ++i) {
            w.planarA[i] = pre[(size_t)i * 2];
            w.planarB[i] = pre[(size_t)i * 2 + 1];
        }
        float* inCh[2] = { w.planarA.data(), w.planarB.data() };
        w.stretch->seek(inCh, inLat, speed);

        w.mediaBase = (double)startFrame / (double)w.srcRate;
        w.speed = speed;
        w.resampler.Reset();
        w.resampler.Configure(w.srcRate, kDeviceRate, kOutChannels);
        w.outProduced = 0;
        w.stretchOutRem = 0.0;
        w.pendingInput.clear();
        w.stretchSkip = (int64_t)outLat;

        bool ok = true;
        int inChunk = 2048;
        if (speed < 1.0) inChunk = std::max(64, (int)(4096 * speed));
        inChunk = std::min(inChunk, 2048);
        std::vector<float> inBuf((size_t)inChunk * kOutChannels);

        for (;;) {
            if (IsEpochCancelled(w, epoch)) return false;
            ma_uint64 got = 0;
            ma_result rr = ma_decoder_read_pcm_frames(&w.decoder, inBuf.data(), inChunk, &got);
            if (rr != MA_SUCCESS && rr != MA_AT_END) break;
            if (got > 0) {
                if (!FeedStretch(w, epoch, speed, inBuf.data(), (int)got, ok)) return false;
            }
            if (got == 0 || rr == MA_AT_END) break;
        }

        if (IsEpochCancelled(w, epoch)) return false;
        if (!FeedTailZeros(w, epoch, speed, inLat, ok)) return false;
        if (!FlushStretch(w, epoch, outLat, speed, ok)) return false;
        return ok;
    }

    bool RunPipeline(WorkerState& w, uint64_t epoch, const WorkerCmd& cmd) {
        uint64_t startFrame = 0;
        if (cmd.seekSec > 0.0 && w.srcRate > 0) {
            double f = cmd.seekSec * (double)w.srcRate;
            if (f < 0) f = 0;
            startFrame = (uint64_t)std::llround(f);
            if (w.totalFrames > 0 && startFrame > w.totalFrames) startFrame = w.totalFrames;
        }
        double speed = cmd.speed;
        if (!std::isfinite(speed)) speed = 1.0;
        speed = std::clamp(speed, 0.1, 10.0);
        if (std::fabs(speed - 1.0) < 1e-9) {
            if (w.stretch) {
                w.stretch.reset();
                w.stretchRate = 0;
                w.pendingInput.clear();
                w.pendingInput.shrink_to_fit();
                w.planarA.clear(); w.planarA.shrink_to_fit();
                w.planarB.clear(); w.planarB.shrink_to_fit();
                w.stretchOutA.clear(); w.stretchOutA.shrink_to_fit();
                w.stretchOutB.clear(); w.stretchOutB.shrink_to_fit();
                w.stretchOut.clear(); w.stretchOut.shrink_to_fit();
            }
            w.stretchRate = 0;
            return RunDirect(w, epoch, startFrame);
        }
        return RunStretchStreaming(w, epoch, startFrame, speed);
    }

    bool RunDirect(WorkerState& w, uint64_t epoch, uint64_t startFrame) {
        if (w.totalFrames > 0 && startFrame >= w.totalFrames) return true;
        if (!SeekDecoder(w, startFrame)) return true;
        w.mediaBase = (double)startFrame / (double)w.srcRate;
        w.speed = 1.0;
        w.resampler.Reset();
        w.resampler.Configure(w.srcRate, kDeviceRate, kOutChannels);
        w.outProduced = 0;

        std::vector<float> inBuf((size_t)kDecodeChunkFrames * kOutChannels);
        bool ok = true;
        for (;;) {
            if (IsEpochCancelled(w, epoch)) return false;
            ma_uint64 got = 0;
            ma_result rr = ma_decoder_read_pcm_frames(&w.decoder, inBuf.data(), kDecodeChunkFrames, &got);
            if (rr != MA_SUCCESS && rr != MA_AT_END) break;
            if (got > 0) w.resampler.Push(inBuf.data(), (uint32_t)got);
            DrainResampler(w, epoch, false, ok);
            if (!ok) return false;
            if (got == 0 || rr == MA_AT_END) {
                DrainResampler(w, epoch, true, ok);
                return ok;
            }
        }
        DrainResampler(w, epoch, true, ok);
        return ok;
    }

    void WorkerLoop() {
        WorkerState& w = ws;
        for (;;) {
            if (m_quit.load(std::memory_order_acquire)) break;
            uint64_t epoch = m_streamEpoch.load(std::memory_order_acquire);
            WorkerCmd cmd;
            {
                std::lock_guard<std::mutex> lock(m_cmdMutex);
                cmd = m_cmd;
            }

            if (!cmd.loaded) {
                if (w.decoderOpen || w.stretch) ReleaseWorker(w);
                w.epoch = epoch;
                WaitForSingleObject(m_cmdEvent, INFINITE);
                continue;
            }

            if (epoch != w.epoch) {
                ReleaseWorker(w);
                w.epoch = epoch;
                if (!OpenDecoder(w, cmd.path)) {
                    m_sourceEndedEpoch.store(epoch, std::memory_order_release);
                    WaitForSingleObject(m_cmdEvent, INFINITE);
                    continue;
                }
                bool finished = RunPipeline(w, epoch, cmd);
                if (m_quit.load(std::memory_order_acquire)) {
                    ReleaseWorker(w);
                    break;
                }
                if (m_streamEpoch.load(std::memory_order_acquire) != epoch) {
                    ReleaseWorker(w);
                    continue;
                }
                if (finished) {
                    m_sourceEndedEpoch.store(epoch, std::memory_order_release);
                    ReleaseWorker(w);
                    WaitForSingleObject(m_cmdEvent, INFINITE);
                    continue;
                }
                ReleaseWorker(w);
                continue;
            }

            WaitForSingleObject(m_cmdEvent, INFINITE);
        }
        ReleaseWorker(w);
    }

    // ================= 设备管理 (主线程) =================
    bool InitDeviceLocked() {
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = kOutChannels;
        cfg.sampleRate = kDeviceRate;
        cfg.periodSizeInMilliseconds = 10;
        cfg.periods = 5;  // Keep callback granularity, request more device headroom.
        cfg.dataCallback = &Impl::DataCallbackProc;
        cfg.notificationCallback = &Impl::NotificationProc;
        cfg.pUserData = this;
        cfg.noClip = MA_TRUE;   // 由消费端自行限幅
        ma_result r = ma_device_init(nullptr, &cfg, &m_device);
        if (r != MA_SUCCESS) {
            m_errorDetail = WidenAscii(ma_result_description(r));
            return false;
        }
        m_deviceInited = true;
        r = ma_device_start(&m_device);
        if (r != MA_SUCCESS) {
            m_errorDetail = WidenAscii(ma_result_description(r));
            ma_device_uninit(&m_device);
            m_deviceInited = false;
            m_deviceStarted = false;
            return false;
        }
        m_deviceStarted = true;
        m_deviceLost.store(false, std::memory_order_release);
        return true;
    }

    bool DeviceRunning() const {
        if (m_offline) return true;
        if (!m_deviceInited || !m_deviceStarted) return false;
        if (m_deviceLost.load(std::memory_order_acquire)) return false;
        return ma_device_get_state(&m_device) == ma_device_state_started;
    }

    bool TryRecoverDevice() {
        if (m_offline) return true;
        ULONGLONG now = GetTickCount64();
        if (m_lastDeviceRetry != 0 && now - m_lastDeviceRetry < 1000) {
            return DeviceRunning();
        }
        m_lastDeviceRetry = now;
        if (m_deviceInited) {
            ma_device_state state = ma_device_get_state(&m_device);
            if (state != ma_device_state_started) {
                if (ma_device_start(&m_device) == MA_SUCCESS) {
                    m_deviceStarted = true;
                    if (ma_device_get_state(&m_device) == ma_device_state_started) {
                        m_deviceLost.store(false, std::memory_order_release);
                        return true;
                    }
                }
            }
            m_deviceStarted = false;
            ma_device_uninit(&m_device);
            m_deviceInited = false;
        }
        return InitDeviceLocked();
    }

    void StartWorker() {
        m_quit.store(false, std::memory_order_release);
        m_flushAck.store(0, std::memory_order_release);
        m_sourceEndedEpoch.store(0, std::memory_order_release);
        m_writePos.store(0, std::memory_order_relaxed);
        m_metaWrite.store(0, std::memory_order_relaxed);
        m_readPos.store(0, std::memory_order_relaxed);
        m_metaRead.store(0, std::memory_order_relaxed);
        m_consumerEpoch = 0;
        m_consumerRead = 0;
        m_consumerMetaRead = 0;
        m_curRemain = 0;
        m_curTotal = 0;
        m_fadeSeenId = 0;
        m_fadeCmdId.store(0, std::memory_order_release);
        for (auto& slot : m_fadeSlots) slot = FadeCmdSlot{};
        m_fadeLocalMode = FadeNone;
        m_fadeDurationFrames = 0;
        m_fadeFramesDone = 0;
        m_fadeDonePosted = false;
        m_endPostedSession = 0;
        m_endPostedGeneration = 0;
        m_worker = std::thread([this]() { WorkerLoop(); });
    }

    void StopWorker() {
        m_quit.store(true, std::memory_order_release);
        if (m_cmdEvent) SetEvent(m_cmdEvent);
        if (m_spaceEvent) SetEvent(m_spaceEvent);
        if (m_worker.joinable()) {
            if (std::this_thread::get_id() == m_worker.get_id()) {
                m_worker.detach();
            } else {
                m_worker.join();
            }
        }
    }

    void IssueFadeCmd(uint32_t mode, uint32_t frames) {
        uint32_t oldId = m_fadeCmdId.load(std::memory_order_relaxed);
        uint32_t nextId = NextNonZero(oldId);
        FadeCmdSlot& slot = m_fadeSlots[nextId % kFadeSlots];
        slot.mode = mode;
        slot.frames = frames;
        m_fadeCmdId.store(nextId, std::memory_order_release);
    }

    void PushWorkerCmd(bool loaded, const std::wstring& path, double speed, double seekSec) {
        {
            std::lock_guard<std::mutex> lock(m_cmdMutex);
            m_cmd.loaded = loaded;
            m_cmd.path = path;
            m_cmd.speed = speed;
            m_cmd.seekSec = seekSec;
            uint64_t e = m_streamEpoch.fetch_add(1, std::memory_order_acq_rel) + 1;
            m_cmd.epoch = e;
        }
        if (m_cmdEvent) SetEvent(m_cmdEvent);
    }

    std::wstring CopyPath() const {
        std::lock_guard<std::mutex> lock(m_pathMutex);
        return m_currentPath;
    }

    // ================= 响度 =================
    double GetLoudnessLUFS(const std::wstring& filePath) {
        WIN32_FILE_ATTRIBUTE_DATA fad;
        ULONGLONG sz = 0;
        FILETIME mt = {};
        bool fileOk = GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad) != 0;
        if (fileOk) {
            sz = ((ULONGLONG)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            mt = fad.ftLastWriteTime;
        }
        double cached = 0.0;
        {
            std::lock_guard<std::mutex> lock(m_loudnessMutex);
            if (fileOk && m_loudnessCache.Get(filePath, (uint64_t)sz,
                                              mt.dwHighDateTime, mt.dwLowDateTime, cached)) {
                return cached;
            }
        }
        double lufs = MeasureLoudnessLUFS(filePath);
        if (fileOk) {
            std::lock_guard<std::mutex> lock(m_loudnessMutex);
            m_loudnessCache.Put(filePath, lufs, (uint64_t)sz,
                                mt.dwHighDateTime, mt.dwLowDateTime);
        }
        return lufs;
    }
};

namespace {

bool ProbeDecoderFile(const std::wstring& path, DecoderProbe& info) {
    ma_decoder probe;
    ma_decoder_config pcfg = ma_decoder_config_init_default();
    if (ma_decoder_init_file_w(path.c_str(), &pcfg, &probe) != MA_SUCCESS) return false;
    ma_format fmt = ma_format_unknown;
    ma_uint32 ch = 0, sr = 0;
    ma_result r = ma_decoder_get_data_format(&probe, &fmt, &ch, &sr, nullptr, 0);
    ma_decoder_uninit(&probe);
    if (r != MA_SUCCESS || sr == 0 || ch == 0) return false;
    info.sampleRate = sr;
    info.nativeChannels = ch;
    info.decoderChannels = ch == 1 ? 1 : 2;

    ma_decoder dec;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 2, 0);
    if (ma_decoder_init_file_w(path.c_str(), &cfg, &dec) != MA_SUCCESS) return false;
    ma_uint64 len = 0;
    if (ma_decoder_get_length_in_pcm_frames(&dec, &len) != MA_SUCCESS) len = 0;

    float tmp[512 * 2];
    ma_uint64 got = 0;
    ma_result rr = ma_decoder_read_pcm_frames(&dec, tmp, 512, &got);
    ma_decoder_uninit(&dec);
    if (rr != MA_SUCCESS && rr != MA_AT_END) return false;
    if (got == 0) return false;
    info.totalFrames = len;
    return true;
}

double MeasureLoudnessLUFS(const std::wstring& filePath) {
    ma_decoder probe;
    ma_decoder_config pcfg = ma_decoder_config_init_default();
    if (ma_decoder_init_file_w(filePath.c_str(), &pcfg, &probe) != MA_SUCCESS) return -70.0;
    ma_format pfmt = ma_format_unknown;
    ma_uint32 pch = 0, psr = 0;
    ma_result pr = ma_decoder_get_data_format(&probe, &pfmt, &pch, &psr, nullptr, 0);
    ma_decoder_uninit(&probe);
    if (pr != MA_SUCCESS || psr == 0 || pch == 0) return -70.0;

    int fs = (int)psr;
    int chans = pch > 2 ? 2 : (int)pch;
    ma_decoder dec;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, (ma_uint32)chans, 0);
    if (ma_decoder_init_file_w(filePath.c_str(), &cfg, &dec) != MA_SUCCESS) return -70.0;
    ma_format dfmt = ma_format_unknown;
    ma_uint32 dch = 0, dsr = 0;
    if (ma_decoder_get_data_format(&dec, &dfmt, &dch, &dsr, nullptr, 0) == MA_SUCCESS && dsr > 0) {
        fs = (int)dsr;
        if (dch > 0 && (int)dch <= 2) chans = (int)dch;
    }

    LoudnessAnalyzer analyzer;
    analyzer.Reset(fs, chans);
    const int blockFrames = (int)(0.4 * fs);
    std::vector<float> pcm((size_t)blockFrames * chans);
    for (;;) {
        ma_uint64 got = 0;
        ma_result rr = ma_decoder_read_pcm_frames(&dec, pcm.data(), (ma_uint64)blockFrames, &got);
        if (got > 0) analyzer.AddFrames(pcm.data(), (int)got);
        if (rr != MA_SUCCESS || got == 0) break;
    }
    ma_decoder_uninit(&dec);
    return analyzer.Result();
}

}  // namespace

// ============================================
// AudioEngine 公有接口
// ============================================

AudioEngine::AudioEngine() : m_impl(std::make_unique<Impl>()) {}

AudioEngine::~AudioEngine() {
    Cleanup();
}

bool AudioEngine::Initialize(HWND hwnd) {
    (void)hwnd;
    Impl& d = *m_impl;
    if (d.m_initialized) return true;
    d.m_offline = false;
    if (d.m_ring.size() != (size_t)kRingFrames * kOutChannels)
        d.m_ring.assign((size_t)kRingFrames * kOutChannels, 0.0f);
    if (!d.m_cmdEvent) d.m_cmdEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d.m_spaceEvent) d.m_spaceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d.m_cmdEvent || !d.m_spaceEvent) {
        d.m_error = AudioError::InitFailed;
        d.m_errorDetail = L"无法创建同步事件";
        if (d.m_cmdEvent) { CloseHandle(d.m_cmdEvent); d.m_cmdEvent = nullptr; }
        if (d.m_spaceEvent) { CloseHandle(d.m_spaceEvent); d.m_spaceEvent = nullptr; }
        return false;
    }
    d.m_quitting.store(false, std::memory_order_release);
    d.m_deviceLost.store(false, std::memory_order_release);
    d.m_lastDeviceRetry = 0;
    // 先启动工作线程并完成消费端状态初始化, 再启动设备, 避免首个回调与初始化竞争
    d.StartWorker();
    if (!d.InitDeviceLocked()) {
        d.m_error = AudioError::InitFailed;
        d.StopWorker();
        CloseHandle(d.m_cmdEvent); d.m_cmdEvent = nullptr;
        CloseHandle(d.m_spaceEvent); d.m_spaceEvent = nullptr;
        return false;
    }
    d.m_initialized = true;
    d.m_error = AudioError::Success;
    d.m_errorDetail.clear();
    return true;
}

void AudioEngine::Cleanup() {
    if (!m_impl) return;
    Impl& d = *m_impl;
    if (!d.m_initialized && !d.m_worker.joinable() && !d.m_cmdEvent && !d.m_spaceEvent) return;
    d.m_quitting.store(true, std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_fading.store(false, std::memory_order_release);
    d.m_loaded.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(d.m_cmdMutex);
        d.m_cmd.loaded = false;
    }
    d.StopWorker();
    if (!d.m_offline) {
        if (d.m_deviceInited) {
            ma_device_uninit(&d.m_device);
            d.m_deviceInited = false;
            d.m_deviceStarted = false;
        }
    }
    if (d.m_cmdEvent) { CloseHandle(d.m_cmdEvent); d.m_cmdEvent = nullptr; }
    if (d.m_spaceEvent) { CloseHandle(d.m_spaceEvent); d.m_spaceEvent = nullptr; }
    d.m_initialized = false;
    d.m_offline = false;
    d.m_quitting.store(false, std::memory_order_release);
}

#ifdef MUSICPLAYER_TEST_HOOKS
bool AudioEngine::InitializeOfflineForTesting() {
    Impl& d = *m_impl;
    if (d.m_initialized) return true;
    d.m_offline = true;
    d.m_quitting.store(false, std::memory_order_release);
    d.m_ring.assign((size_t)kRingFrames * kOutChannels, 0.0f);
    d.m_cmdEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    d.m_spaceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d.m_cmdEvent || !d.m_spaceEvent) {
        if (d.m_cmdEvent) { CloseHandle(d.m_cmdEvent); d.m_cmdEvent = nullptr; }
        if (d.m_spaceEvent) { CloseHandle(d.m_spaceEvent); d.m_spaceEvent = nullptr; }
        return false;
    }
    d.StartWorker();
    d.m_initialized = true;
    d.m_error = AudioError::Success;
    return true;
}

uint32_t AudioEngine::RenderOfflineForTesting(float* interleavedStereo, uint32_t frames) {
    if (!interleavedStereo || frames == 0) return 0;
    m_impl->ConsumeAudio(interleavedStereo, frames);
    return frames;
}

uint64_t AudioEngine::UnderrunFramesForTesting() const {
    return m_impl ? m_impl->m_underrunFrames.load(std::memory_order_acquire) : 0;
}

void AudioEngine::SimulateDeviceLossForTesting() {
    Impl& d = *m_impl;
    if (!d.m_initialized || d.m_offline) return;
    d.m_deviceLost.store(true, std::memory_order_release);
    d.m_deviceStarted = false;
    if (d.m_deviceInited) ma_device_stop(&d.m_device);
}

float AudioEngine::FinalizeOutputForTesting(float sample) {
    return FinalizeOutputSample(sample);
}
#endif  // MUSICPLAYER_TEST_HOOKS

void AudioEngine::NotifyEndOfSong() {
    Impl& d = *m_impl;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_loaded.store(false, std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.IssueFadeCmd(FadeNone, 0);
    {
        std::lock_guard<std::mutex> lock(d.m_cmdMutex);
        d.m_cmd.loaded = false;
    }
}

void AudioEngine::OnFadeComplete() {
    Impl& d = *m_impl;
    if (!d.m_fading.load(std::memory_order_acquire)) return;
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(true, std::memory_order_release);
    d.IssueFadeCmd(FadeNone, 0);
}

bool AudioEngine::Load(const std::wstring& filePath) {
    Impl& d = *m_impl;
    if (!d.m_initialized) {
        d.m_error = AudioError::InitFailed;
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad)) {
        d.m_error = AudioError::FileNotFound;
        return false;
    }
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        d.m_error = AudioError::FileNotFound;
        return false;
    }
    if (fad.nFileSizeHigh == 0 && fad.nFileSizeLow == 0) {
        d.m_error = AudioError::FileNotFound;
        return false;
    }

    DecoderProbe info;
    if (!ProbeDecoderFile(filePath, info)) {
        d.m_error = AudioError::UnsupportedFormat;
        return false;
    }
    if (info.totalFrames == 0) {
        d.m_error = AudioError::DecodeFailed;
        return false;
    }

    double lengthSec = (double)info.totalFrames / (double)info.sampleRate;

    // 使旧流与旧事件失效
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_session.store(NextNonZero(d.m_session.load(std::memory_order_relaxed)),
                      std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.IssueFadeCmd(FadeNone, 0);
    d.m_songGain.store(1.0f, std::memory_order_release);
    d.m_positionSec.store(0.0, std::memory_order_release);
    d.m_lengthSec.store(lengthSec, std::memory_order_release);
    d.m_srcRate.store(info.sampleRate, std::memory_order_release);
    d.m_totalSourceFrames.store(info.totalFrames, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(d.m_pathMutex);
        d.m_currentPath = filePath;
    }
    d.m_loaded.store(true, std::memory_order_release);
    d.PushWorkerCmd(true, filePath, d.m_speed.load(std::memory_order_acquire), 0.0);
    d.m_error = AudioError::Success;
    return true;
}

void AudioEngine::Unload() {
    Impl& d = *m_impl;
    if (!d.m_initialized) return;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_session.store(NextNonZero(d.m_session.load(std::memory_order_relaxed)),
                      std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.IssueFadeCmd(FadeNone, 0);
    d.m_loaded.store(false, std::memory_order_release);
    d.m_lengthSec.store(0.0, std::memory_order_release);
    d.m_positionSec.store(0.0, std::memory_order_release);
    d.m_totalSourceFrames.store(0, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(d.m_pathMutex);
        d.m_currentPath.clear();
    }
    {
        std::lock_guard<std::mutex> lock(d.m_cmdMutex);
        d.m_cmd.loaded = false;
        d.m_cmd.path.clear();
        uint64_t e = d.m_streamEpoch.fetch_add(1, std::memory_order_acq_rel) + 1;
        d.m_cmd.epoch = e;
    }
    if (d.m_cmdEvent) SetEvent(d.m_cmdEvent);
}

void AudioEngine::Play() {
    Impl& d = *m_impl;
    if (!d.m_loaded.load(std::memory_order_acquire)) return;
    if (d.m_initialized && !d.m_offline && !d.DeviceRunning()) {
        d.m_lastDeviceRetry = 0;
        d.TryRecoverDevice();
    }
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.IssueFadeCmd(FadeNone, 0);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.m_intentPlay.store(true, std::memory_order_release);
    d.m_wantPlay.store(true, std::memory_order_release);
    d.m_playing.store(true, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
}

void AudioEngine::Pause() {
    Impl& d = *m_impl;
    if (!d.m_loaded.load(std::memory_order_acquire)) return;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.IssueFadeCmd(FadeNone, 0);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(true, std::memory_order_release);
}

void AudioEngine::Stop() {
    Impl& d = *m_impl;
    if (!d.m_initialized) return;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.IssueFadeCmd(FadeNone, 0);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    d.m_positionSec.store(0.0, std::memory_order_release);
    if (d.m_loaded.load(std::memory_order_acquire)) {
        std::wstring path = d.CopyPath();
        d.PushWorkerCmd(true, path, d.m_speed.load(std::memory_order_acquire), 0.0);
    }
}

bool AudioEngine::IsPlaying() const {
    return m_impl->m_playing.load(std::memory_order_acquire);
}

bool AudioEngine::IsPaused() const {
    return m_impl->m_paused.load(std::memory_order_acquire);
}

bool AudioEngine::IsLoaded() const {
    return m_impl->m_loaded.load(std::memory_order_acquire);
}

bool AudioEngine::MatchesStream(WPARAM session, LPARAM generation) const {
    uint32_t s = (uint32_t)session;
    uint32_t g = (uint32_t)generation;
    if (s == 0 || g == 0) return false;
    Impl& d = *m_impl;
    return d.m_session.load(std::memory_order_acquire) == s &&
           d.m_generation.load(std::memory_order_acquire) == g;
}

void AudioEngine::PauseFade(DWORD fadeMs) {
    Impl& d = *m_impl;
    if (!d.m_loaded.load(std::memory_order_acquire)) return;
    if (!d.m_playing.load(std::memory_order_acquire) ||
        d.m_fading.load(std::memory_order_acquire)) return;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_fading.store(true, std::memory_order_release);
    d.m_fadeDeadline = GetTickCount64() + (ULONGLONG)fadeMs + 1000;
    uint32_t frames = (uint32_t)((uint64_t)fadeMs * kDeviceRate / 1000);
    d.IssueFadeCmd(FadeOut, frames);
}

void AudioEngine::PlayFade() {
    Impl& d = *m_impl;
    if (!d.m_loaded.load(std::memory_order_acquire)) return;
    if (d.m_initialized && !d.m_offline && !d.DeviceRunning()) {
        d.m_lastDeviceRetry = 0;
        d.TryRecoverDevice();
    }
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.m_intentPlay.store(true, std::memory_order_release);
    d.m_wantPlay.store(true, std::memory_order_release);
    d.m_playing.store(true, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    d.IssueFadeCmd(FadeIn, 200 * kDeviceRate / 1000);
}

bool AudioEngine::IsFading() const {
    return m_impl->m_fading.load(std::memory_order_acquire);
}

void AudioEngine::SetFadeNotify(HWND hwnd, UINT msg) {
    Impl& d = *m_impl;
    d.m_fadeHwnd.store(hwnd, std::memory_order_release);
    d.m_fadeMsg.store(msg, std::memory_order_release);
}

bool AudioEngine::SyncState() {
    Impl& d = *m_impl;
    if (!d.m_initialized) return false;
    bool changed = false;

    if (!d.m_loaded.load(std::memory_order_acquire)) {
        if (d.m_playing.load(std::memory_order_acquire)) {
            d.m_playing.store(false, std::memory_order_release);
            changed = true;
        }
        if (d.m_paused.load(std::memory_order_acquire)) {
            d.m_paused.store(false, std::memory_order_release);
            changed = true;
        }
        if (d.m_fading.load(std::memory_order_acquire)) {
            d.m_fading.store(false, std::memory_order_release);
            changed = true;
        }
        return changed;
    }
    if (d.m_fading.load(std::memory_order_acquire)) return false;

    bool intent = d.m_intentPlay.load(std::memory_order_acquire);
    if (intent) {
        bool ok = d.DeviceRunning();
        if (!ok && !d.m_offline) ok = d.TryRecoverDevice();
        if (ok) {
            if (!d.m_playing.load(std::memory_order_acquire) ||
                d.m_paused.load(std::memory_order_acquire)) {
                d.m_playing.store(true, std::memory_order_release);
                d.m_paused.store(false, std::memory_order_release);
                changed = true;
            }
            if (!d.m_wantPlay.load(std::memory_order_acquire)) {
                d.m_wantPlay.store(true, std::memory_order_release);
            }
        } else {
            if (d.m_playing.load(std::memory_order_acquire) ||
                !d.m_paused.load(std::memory_order_acquire)) {
                d.m_playing.store(false, std::memory_order_release);
                d.m_paused.store(true, std::memory_order_release);
                d.m_wantPlay.store(false, std::memory_order_release);
                changed = true;
            }
        }
    } else {
        if (d.m_playing.load(std::memory_order_acquire)) {
            d.m_playing.store(false, std::memory_order_release);
            changed = true;
        }
    }
    return changed;
}

bool AudioEngine::ResumeAfterSuspend() {
    Impl& d = *m_impl;
    if (!d.m_initialized) return false;
    if (!d.m_loaded.load(std::memory_order_acquire)) return false;
    if (d.m_fading.load(std::memory_order_acquire)) {
        FinishPendingPause();
        return false;
    }
    bool deviceOk = true;
    if (!d.m_offline) {
        d.m_lastDeviceRetry = 0;
        deviceOk = d.DeviceRunning();
        if (!deviceOk) deviceOk = d.TryRecoverDevice();
    }
    if (!d.m_intentPlay.load(std::memory_order_acquire)) {
        // 暂停状态: 可重建设备以便后续播放, 但绝不自动恢复出声
        SyncState();
        return false;
    }
    if (!deviceOk) {
        SyncState();
        return false;
    }
    d.m_wantPlay.store(true, std::memory_order_release);
    d.m_playing.store(true, std::memory_order_release);
    d.m_paused.store(false, std::memory_order_release);
    return true;
}

bool AudioEngine::FinishPendingPause() {
    Impl& d = *m_impl;
    if (!d.m_fading.load(std::memory_order_acquire)) return false;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_fading.store(false, std::memory_order_release);
    d.m_fadeDeadline = 0;
    d.m_intentPlay.store(false, std::memory_order_release);
    d.m_wantPlay.store(false, std::memory_order_release);
    d.m_playing.store(false, std::memory_order_release);
    d.m_paused.store(true, std::memory_order_release);
    d.IssueFadeCmd(FadeNone, 0);
    return true;
}

bool AudioEngine::IsFadeStuck() const {
    Impl& d = *m_impl;
    return d.m_fading.load(std::memory_order_acquire) &&
           d.m_fadeDeadline != 0 && GetTickCount64() >= d.m_fadeDeadline;
}

void AudioEngine::SetVolume(int volume) {
    Impl& d = *m_impl;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    d.m_volume.store(volume, std::memory_order_release);
}

int AudioEngine::GetVolume() const {
    return m_impl->m_volume.load(std::memory_order_acquire);
}

void AudioEngine::SetBalanceEnabled(bool enabled) {
    Impl& d = *m_impl;
    d.m_balanceEnabled.store(enabled, std::memory_order_release);
    ApplyBalance();
}

bool AudioEngine::IsBalanceEnabled() const {
    return m_impl->m_balanceEnabled.load(std::memory_order_acquire);
}

void AudioEngine::ApplyBalance() {
    Impl& d = *m_impl;
    float gain = 1.0f;
    if (d.m_balanceEnabled.load(std::memory_order_acquire)) {
        std::wstring path = d.CopyPath();
        if (!path.empty()) {
            double lufs = d.GetLoudnessLUFS(path);
            gain = LoudnessAnalyzer::ComputeGain(lufs);
        }
    }
    d.m_songGain.store(gain, std::memory_order_release);
}

double AudioEngine::GetPosition() const {
    Impl& d = *m_impl;
    if (!d.m_loaded.load(std::memory_order_acquire)) return 0.0;
    double pos = d.m_positionSec.load(std::memory_order_acquire);
    double len = d.m_lengthSec.load(std::memory_order_acquire);
    if (!std::isfinite(pos) || pos < 0.0) pos = 0.0;
    if (len > 0.0 && pos > len) pos = len;
    return pos;
}

double AudioEngine::GetRenderedMediaSeconds() const {
    return m_impl->m_renderedMediaSec.load(std::memory_order_relaxed);
}

double AudioEngine::GetLength() const {
    return m_impl->m_lengthSec.load(std::memory_order_acquire);
}

void AudioEngine::SetPosition(double seconds) {
    Impl& d = *m_impl;
    if (!d.m_initialized || !d.m_loaded.load(std::memory_order_acquire)) return;
    if (!std::isfinite(seconds) || seconds < 0.0) return;
    double len = d.m_lengthSec.load(std::memory_order_acquire);
    if (len > 0.0 && seconds > len) seconds = len;
    uint32_t rate = d.m_srcRate.load(std::memory_order_acquire);
    uint64_t total = d.m_totalSourceFrames.load(std::memory_order_acquire);
    uint64_t frame = rate > 0 ? (uint64_t)std::llround(seconds * (double)rate) : 0;
    if (total > 0 && frame > total) frame = total;
    double actual = rate > 0 ? (double)frame / (double)rate : seconds;

    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    d.m_positionSec.store(actual, std::memory_order_release);
    std::wstring path = d.CopyPath();
    d.PushWorkerCmd(true, path, d.m_speed.load(std::memory_order_acquire), actual);
}

double AudioEngine::ProbeDuration(const std::wstring& filePath) {
    ma_decoder dec;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 2, 0);
    if (ma_decoder_init_file_w(filePath.c_str(), &cfg, &dec) != MA_SUCCESS) return 0.0;
    ma_format fmt = ma_format_unknown;
    ma_uint32 ch = 0, sr = 0;
    if (ma_decoder_get_data_format(&dec, &fmt, &ch, &sr, nullptr, 0) != MA_SUCCESS || sr == 0) {
        ma_decoder_uninit(&dec);
        return 0.0;
    }
    ma_uint64 frames = 0;
    ma_result r = ma_decoder_get_length_in_pcm_frames(&dec, &frames);
    ma_decoder_uninit(&dec);
    if (r != MA_SUCCESS || frames == 0) return 0.0;
    double secs = (double)frames / (double)sr;
    return secs > 0.0 ? secs : 0.0;
}

void AudioEngine::SetSpeed(double speed) {
    Impl& d = *m_impl;
    if (!std::isfinite(speed)) return;
    speed = std::clamp(speed, 0.1, 10.0);
    double old = d.m_speed.load(std::memory_order_acquire);
    if (std::fabs(old - speed) < 1e-12) return;
    d.m_speed.store(speed, std::memory_order_release);
    if (!d.m_initialized || !d.m_loaded.load(std::memory_order_acquire)) return;
    d.m_generation.store(NextNonZero(d.m_generation.load(std::memory_order_relaxed)),
                         std::memory_order_release);
    double pos = d.m_positionSec.load(std::memory_order_acquire);
    std::wstring path = d.CopyPath();
    d.PushWorkerCmd(true, path, speed, pos);
}

double AudioEngine::GetSpeed() const {
    return m_impl->m_speed.load(std::memory_order_acquire);
}

std::wstring AudioEngine::GetFormattedMetadata() const {
    Impl& d = *m_impl;
    if (!d.m_loaded.load(std::memory_order_acquire)) return L"";
    std::wstring path = d.CopyPath();
    if (path.empty()) return L"";

    MetadataParser::TrackTags tags;
    MetadataParser::ParseFileTags(path, tags);
    std::wstring wa = Utf8OrAnsiToWide(tags.artist);
    std::wstring wt = Utf8OrAnsiToWide(tags.title);
    if (!wa.empty() && !wt.empty()) return wa + L" - " + wt;
    if (!wt.empty()) return wt;
    if (!wa.empty()) return wa;
    return L"";
}

void AudioEngine::SetNotifyWindow(HWND hwnd, UINT msg) {
    Impl& d = *m_impl;
    d.m_notifyHwnd.store(hwnd, std::memory_order_release);
    d.m_notifyMsg.store(msg, std::memory_order_release);
}

AudioError AudioEngine::GetError() const {
    return m_impl->m_error;
}

std::wstring AudioEngine::GetErrorMessage() const {
    Impl& d = *m_impl;
    switch (d.m_error) {
        case AudioError::Success:           return L"";
        case AudioError::FileNotFound:      return L"文件不存在或无法访问";
        case AudioError::UnsupportedFormat: return L"不支持此音频格式";
        case AudioError::MissingCodec:      return L"缺少所需的解码器";
        case AudioError::UnsupportedParam:  return L"不支持的音频格式参数";
        case AudioError::DecodeFailed:      return L"解码失败";
        case AudioError::InitFailed:
            return d.m_errorDetail.empty() ? L"音频引擎未初始化" : (L"音频引擎未初始化: " + d.m_errorDetail);
        case AudioError::Unknown:           return L"未知错误";
    }
    return L"未知错误";
}
