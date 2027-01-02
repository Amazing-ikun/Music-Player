// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <windows.h>
#include "LoudnessCache.h"

// ============================================
// AudioEngine - 本地音频引擎 (miniaudio 解码/输出 + Signalsmith 变速)
// ============================================
// 职责: 音频设备管理、MP3/FLAC/WAV/M4A 流式解码、变速不变调、音量平衡、进度与淡出。
// 第三方实现类型全部隐藏在 AudioEngine.cpp 内。
// ============================================

enum class AudioError {
    Success = 0,
    FileNotFound,       // 文件不存在或无法访问
    UnsupportedFormat,  // 不支持此音频格式
    MissingCodec,       // 缺少所需的解码器
    UnsupportedParam,   // 不支持的音频格式参数
    DecodeFailed,       // 解码失败
    InitFailed,         // 音频引擎未初始化
    Unknown             // 未知错误
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // 初始化/清理
    bool Initialize(HWND hwnd);
    void Cleanup();

    // 歌曲结束通知 (主线程处理后调用)
    void NotifyEndOfSong();
    // 淡出完成 (主窗口在 WM_APP_FADE_DONE 中调用)
    void OnFadeComplete();

    // 文件加载/卸载
    bool Load(const std::wstring& filePath);
    void Unload();

    // 播放控制
    void Play();
    void Pause();
    void Stop();
    bool IsPlaying() const;
    bool IsPaused() const;
    bool IsLoaded() const;

    // 事件校验: WPARAM=会话序号, LPARAM=操作代次 (均为非零 32 位整数)
    bool MatchesStream(WPARAM session, LPARAM generation) const;

    // 淡入淡出
    void PauseFade(DWORD fadeMs = 500);
    void PlayFade();
    bool IsFading() const;
    void SetFadeNotify(HWND hwnd, UINT msg);

    // 后端无关的播放状态对账 (设备丢失/休眠后恢复)
    bool SyncState();
    bool ResumeAfterSuspend();
    bool FinishPendingPause();
    bool IsFadeStuck() const;

    // 音量 (0-100)
    void SetVolume(int volume);
    void SetExternalMute(bool muted);
    int GetVolume() const;

    // 音量平衡
    void SetBalanceEnabled(bool enabled);
    bool IsBalanceEnabled() const;
    void ApplyBalance();

    // 进度 (秒)
    double GetPosition() const;
    // Lifetime media seconds rendered, excluding seeks and underrun silence.
    double GetRenderedMediaSeconds() const;
    double GetLength() const;
    void SetPosition(double seconds);

    // 独立解码探测时长, 不发声, 不影响当前播放; 失败返回 0
    static double ProbeDuration(const std::wstring& filePath);

    // 倍速 (0.1 ~ 10.0, 非有限数值忽略)
    void SetSpeed(double speed);
    double GetSpeed() const;

    // 元数据 (播放/加载时读取)
    std::wstring GetFormattedMetadata() const;

    // 通知窗口
    void SetNotifyWindow(HWND hwnd, UINT msg);

    // 错误码接口
    AudioError GetError() const;
    std::wstring GetErrorMessage() const;

#ifdef MUSICPLAYER_TEST_HOOKS
    // 离线测试入口: 不打开音频设备, 由 RenderOfflineForTesting 手动驱动消费端
    bool InitializeOfflineForTesting();
    uint32_t RenderOfflineForTesting(float* interleavedStereo, uint32_t frames);
    uint64_t UnderrunFramesForTesting() const;
    // 模拟输出设备意外停掉 (用于验证 SyncState / ResumeAfterSuspend 的恢复逻辑)
    void SimulateDeviceLossForTesting();
    // 最终输出安全处理（NaN/Inf→0，有限值裁剪到 ±1），供离线回归测试
    static float FinalizeOutputForTesting(float sample);
#endif

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
