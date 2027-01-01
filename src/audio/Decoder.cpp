// SPDX-License-Identifier: GPL-3.0-only
#include "Decoder.h"
#include "AudioFormats.h"
#include "PathUtil.h"
#include "TextFile.h"
#include "Logger.h"
#include <chrono>
#include <atomic>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace {
std::atomic<unsigned> opened{0}, closed{0}, failed{0};
using Microsoft::WRL::ComPtr;
constexpr DWORD Audio = MF_SOURCE_READER_FIRST_AUDIO_STREAM;
constexpr double ClockRate = 10000000.0;

// 仅在首次打开 M4A 时加载系统组件。缺少 MF 的系统仍能使用原生解码。
struct MediaRuntime {
    HMODULE platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE reader = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

    template<class T> static T Find(HMODULE module, const char* name) {
        return module ? reinterpret_cast<T>(GetProcAddress(module, name)) : nullptr;
    }
    decltype(&MFStartup) start = Find<decltype(&MFStartup)>(platform, "MFStartup");
    decltype(&MFShutdown) stop = Find<decltype(&MFShutdown)>(platform, "MFShutdown");
    decltype(&MFCreateMediaType) createType = Find<decltype(&MFCreateMediaType)>(platform, "MFCreateMediaType");
    decltype(&MFCreateSourceReaderFromURL) open =
        Find<decltype(&MFCreateSourceReaderFromURL)>(reader, "MFCreateSourceReaderFromURL");
    bool ready = start && stop && createType && open && SUCCEEDED(start(MF_VERSION, MFSTARTUP_LITE));

    ~MediaRuntime() {
        if (ready) stop();
        if (reader) FreeLibrary(reader);
        if (platform) FreeLibrary(platform);
    }
};

struct Apartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

using Clock = std::chrono::steady_clock;
double ElapsedMs(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

struct Source {
    ma_data_source_base base{};
    Apartment apartment;
    ComPtr<IMFSourceReader> reader;
    UINT32 rate = 0, channels = 0;
    ma_uint64 cursor = 0, length = 0;
    std::vector<float> samples;
    size_t offset = 0;
    bool align = false;
    bool eof = false;
    unsigned trace = 0;
    bool initialized = false;
    double startupMs = 0, openMs = 0, firstReadMs = -1, sourceMs = 0;
    ULONGLONG started = GetTickCount64();

    ~Source() {
        if (trace && KeepMediaTiming(trace, initialized, startupMs, openMs, firstReadMs))
            LogMediaTiming(startupMs, openMs, firstReadMs, sourceMs, started, trace, initialized);
    }

    ma_result NextBlock() {
        if (eof) return MA_AT_END;
        ComPtr<IMFSample> sample;
        DWORD flags = 0;
        LONGLONG time = 0;
        if (FAILED(reader->ReadSample(Audio, 0, nullptr, &flags, &time, &sample)) ||
            (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)))
            return MA_ERROR;
        eof = (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
        if (!sample) return eof ? MA_AT_END : MA_SUCCESS;

        ComPtr<IMFMediaBuffer> buffer;
        DWORD bytes = 0;
        const size_t stride = channels * sizeof(float);
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) ||
            FAILED(buffer->GetCurrentLength(&bytes)) || !bytes ||
            bytes % stride || bytes > 16 * 1024 * 1024) return MA_ERROR;

        // Seek 可能落在目标之前的压缩帧。丢弃预读部分，维持播放器的 PCM 帧坐标。
        size_t skip = 0;
        if (align) {
            const double delta = double(cursor) - std::round(time * (rate / ClockRate));
            if (delta >= bytes / stride) return MA_SUCCESS;
            if (delta > 0) skip = size_t(delta) * channels;
            align = false;
        }
        samples.resize(bytes / sizeof(float));
        BYTE* data = nullptr;
        DWORD actual = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &actual))) {
            samples.clear();
            offset = 0;
            return MA_ERROR;
        }
        if (actual == bytes) std::memcpy(samples.data(), data, bytes);
        buffer->Unlock();
        if (actual != bytes) {
            samples.clear();
            offset = 0;
            return MA_ERROR;
        }
        offset = skip;
        return MA_SUCCESS;
    }
};

ma_result Read(void* ptr, void* out, ma_uint64 count, ma_uint64* got) {
    auto& s = *static_cast<Source*>(ptr);
    *got = 0;
    while (*got < count && s.cursor < s.length) {
        if (s.offset == s.samples.size()) {
            const bool measure = s.trace && s.firstReadMs < 0;
            const auto start = measure ? Clock::now() : Clock::time_point{};
            const auto result = s.NextBlock();
            if (measure && !s.samples.empty()) s.firstReadMs = ElapsedMs(start);
            if (result == MA_AT_END) break;
            if (result != MA_SUCCESS) return result;
            if (s.offset == s.samples.size()) continue;
        }
        const auto frames = (std::min<ma_uint64>)({count - *got, s.length - s.cursor,
                                                   (s.samples.size() - s.offset) / s.channels});
        if (out) std::memcpy(static_cast<float*>(out) + *got * s.channels,
                             s.samples.data() + s.offset, frames * s.channels * sizeof(float));
        s.offset += frames * s.channels;
        *got += frames;
        s.cursor += frames;
    }
    return *got ? MA_SUCCESS : MA_AT_END;
}

ma_result Seek(void* ptr, ma_uint64 target) {
    auto& s = *static_cast<Source*>(ptr);
    if (target > s.length) return MA_INVALID_ARGS;
    PROPVARIANT v{};
    v.vt = VT_I8;
    const auto preroll = (std::min<ma_uint64>)(target, s.rate / 10);
    v.hVal.QuadPart = LONGLONG((target - preroll) * ClockRate / s.rate);
    if (FAILED(s.reader->SetCurrentPosition(GUID_NULL, v))) return MA_ERROR;
    s.samples.clear();
    s.offset = 0;
    s.cursor = target;
    s.align = target != 0;
    s.eof = false;
    return MA_SUCCESS;
}

ma_data_source_vtable dataOps = {
    Read, Seek,
    [](void* p, ma_format* format, ma_uint32* channels, ma_uint32* rate, ma_channel* map, size_t cap) {
        auto& s = *static_cast<Source*>(p);
        if (format) *format = ma_format_f32;
        if (channels) *channels = s.channels;
        if (rate) *rate = s.rate;
        if (map) ma_channel_map_init_standard(ma_standard_channel_map_default, map, cap, s.channels);
        return MA_SUCCESS;
    },
    [](void* p, ma_uint64* value) { *value = static_cast<Source*>(p)->cursor; return MA_SUCCESS; },
    [](void* p, ma_uint64* value) { *value = static_cast<Source*>(p)->length; return MA_SUCCESS; },
    nullptr, 0
};

ma_result OpenM4A(void*, const wchar_t* path, const ma_decoding_backend_config*,
                  const ma_allocation_callbacks*, void** out) {
    // The source reader also accepts URLs. Limit this backend to existing local/UNC files.
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return MA_ERROR;
    auto s = std::make_unique<Source>();
    if (FAILED(s->apartment.status) && s->apartment.status != RPC_E_CHANGED_MODE) return MA_ERROR;
#ifdef MUSICPLAYER_DIAGNOSTICS
    static const bool timing = GetFileAttributesW((GetExeDirectory() + L"\\mf-timing.enabled").c_str())
                               != INVALID_FILE_ATTRIBUTES;
#else
    constexpr bool timing = false;
#endif
    static std::atomic<unsigned> traced{0};
    if (timing) s->trace = traced.fetch_add(1, std::memory_order_relaxed) + 1;
    const auto startup = Clock::now();
    static MediaRuntime mf;
    s->startupMs = ElapsedMs(startup);
    const auto open = Clock::now();
    if (!mf.ready || FAILED(mf.open(path, nullptr, &s->reader))) return MA_ERROR;
    s->sourceMs = ElapsedMs(open);
    ComPtr<IMFMediaType> requested, actual;
    if (FAILED(s->reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE)) ||
        FAILED(s->reader->SetStreamSelection(Audio, TRUE)) ||
        FAILED(mf.createType(&requested)) ||
        FAILED(requested->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(requested->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float)) ||
        FAILED(s->reader->SetCurrentMediaType(Audio, nullptr, requested.Get())) ||
        FAILED(s->reader->GetCurrentMediaType(Audio, &actual)) ||
        FAILED(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &s->rate)) ||
        FAILED(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &s->channels)) ||
        !s->rate || !s->channels || s->channels > MA_MAX_CHANNELS) return MA_ERROR;

    PROPVARIANT duration{};
    if (FAILED(s->reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE,
                                                  MF_PD_DURATION, &duration))) return MA_ERROR;
    if (duration.vt == VT_UI8 && duration.uhVal.QuadPart <= INT64_MAX)
        s->length = ma_uint64(std::round(duration.uhVal.QuadPart * (s->rate / ClockRate)));
    PropVariantClear(&duration);
    if (!s->length) return MA_ERROR;
    auto config = ma_data_source_config_init();
    config.vtable = &dataOps;
    if (ma_data_source_init(&config, &s->base) != MA_SUCCESS) return MA_ERROR;
    s->openMs = ElapsedMs(open);
    s->initialized = true;
    *out = s.release();
    return MA_SUCCESS;
}

ma_decoding_backend_vtable backend = {
    nullptr, nullptr, OpenM4A, nullptr,
    [](void*, void* ptr, const ma_allocation_callbacks*) {
        ma_data_source_uninit(ptr);
        delete static_cast<Source*>(ptr);
    }
};
}  // namespace

ma_result OpenAudioFile(const std::wstring& path, ma_decoder_config config, ma_decoder* decoder) {
    static ma_decoding_backend_vtable* backends[] = {&backend};
    if (PathUtil::HasExtension(path, AudioFormats::M4A.data())) {
        config.ppCustomBackendVTables = backends;
        config.customBackendCount = 1;
    }
    auto result = ma_decoder_init_file_w(path.c_str(), &config, decoder);
    (result == MA_SUCCESS ? opened : failed).fetch_add(1, std::memory_order_relaxed);
    return result;
}

void CloseAudioFile(ma_decoder* decoder) {
    ma_decoder_uninit(decoder);
    closed.fetch_add(1, std::memory_order_relaxed);
}

DecoderCounts GetDecoderCounts() {
    return {opened.load(), closed.load(), failed.load()};
}
