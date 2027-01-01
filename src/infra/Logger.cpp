// SPDX-License-Identifier: GPL-3.0-only
#include "Logger.h"
#include "RecordTiming.h"
#include "ResourceMonitor.h"
#include "Decoder.h"
#include "AudioFormats.h"
#include "PathUtil.h"
#include <psapi.h>
#include "TextFile.h"

#include <windows.h>
#include <cstdarg>
#include <ctime>
#include <mutex>
#include <string>

namespace {

std::mutex g_logMutex;

// 落盘一行, 不把消息本身当作格式串, 避免消息中的 '%' 触发未定义行为
void WriteLine(const std::wstring& message, const wchar_t* filename = L"\\.error.log") {
    std::lock_guard<std::mutex> lock(g_logMutex);

    std::wstring filePath = GetExeDirectory() + filename;
    HANDLE hFile = CreateFileW(filePath.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return;

    // 空文件先写 UTF-8 BOM, 便于文本编辑器正确识别编码
    if (GetFileSize(hFile, NULL) == 0) {
        const BYTE bomUtf8[] = { 0xEF, 0xBB, 0xBF };
        DWORD written = 0;
        WriteFile(hFile, bomUtf8, 3, &written, NULL);
    }
    SetFilePointer(hFile, 0, NULL, FILE_END);

    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    wchar_t ts[64];
    wcsftime(ts, 64, L"[%Y-%m-%d %H:%M:%S] ", t);

    // 与项目其它文件一致, 用 UTF-8 落盘, 避免裸写 UTF-16LE 导致日志被读成乱码
    std::string line = WideToUtf8(std::wstring(ts) + message + L"\n");
    DWORD written = 0;
    WriteFile(hFile, line.data(), (DWORD)line.size(), &written, NULL);
    CloseHandle(hFile);
}

}  // namespace

bool ResourceMonitor::Enabled() const {
#ifdef MUSICPLAYER_DIAGNOSTICS
    static const bool enabled = GetFileAttributesW((GetExeDirectory() + L"\\resources.enabled").c_str())
                                != INVALID_FILE_ATTRIBUTES;
    return enabled;
#else
    return false;
#endif
}

// UI thread only. Aggregate switch costs between samples to avoid logging during repaint.
void ResourceMonitor::Sample(const wchar_t* event, int songs, bool m4a, bool record, HBITMAP cover) {
    if (!Enabled()) return;
    const HANDLE process = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX mem{};
    DWORD handles = 0;
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem)) ||
        !GetProcessHandleCount(process, &handles) ||
        !GetProcessTimes(process, &creation, &exit, &kernel, &user)) return;
    auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    const auto now = Clock::now();
    const auto used = ticks(kernel) + ticks(user);
    const double seconds = std::chrono::duration<double>(now - previous).count();
    const auto cores = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    const double cpu = previous != Clock::time_point{} && seconds > 0 && cores
                     ? (used - cpuTicks) / (100000.0 * seconds * cores) : -1;
    previous = now;
    cpuTicks = used;
    BITMAP bm{};
    if (cover) GetObjectW(cover, sizeof(bm), &bm);
    auto counts = GetDecoderCounts();
    MEMORYSTATUSEX sys{};
    sys.dwLength = sizeof(sys);
    bool ok = GlobalMemoryStatusEx(&sys);
    wchar_t msg[768]{};
    swprintf(msg, 768, L"%ls pid=%lu songs=%d m4a=%d record=%d cpu_pct=%.2f ws_KiB=%llu private_KiB=%llu "
             L"gdi=%lu user=%lu handles=%lu cover=%ldx%ld opened=%u closed=%u failed=%u "
             L"enter=%u/%.2f leave=%u/%.2f wallpaper=%u/%.2f artwork=%u/%.2f faults=%lu avail_MiB=%lld load_pct=%d tick_ms=%llu",
             event, GetCurrentProcessId(), songs, int(m4a), int(record), cpu,
             (unsigned long long)(mem.WorkingSetSize / 1024), (unsigned long long)(mem.PrivateUsage / 1024),
             GetGuiResources(process, GR_GDIOBJECTS), GetGuiResources(process, GR_USEROBJECTS), handles,
             bm.bmWidth, bm.bmHeight, counts.opened, counts.closed, counts.failed,
             enter.count, enter.totalMs, leave.count, leave.totalMs,
             wallpaper.count, wallpaper.totalMs, artwork.count, artwork.totalMs, mem.PageFaultCount,
             ok ? LONGLONG(sys.ullAvailPhys / 1048576) : -1LL, ok ? int(sys.dwMemoryLoad) : -1, GetTickCount64());
    WriteLine(msg, L"\\resources.log");
    enter = leave = wallpaper = artwork = {};
}

void LogArtworkTiming(unsigned long long id, bool cached, bool found, double embedded, double shell, double total) {
    wchar_t line[256]{};
    swprintf(line, 256, L"pid=%lu request=%llu cached=%d found=%d embedded_ms=%.3f shell_ms=%.3f total_ms=%.3f",
             GetCurrentProcessId(), id, int(cached), int(found), embedded, shell, total);
    WriteLine(line, L"\\artwork.log");
}

void LogPlaybackEvent(const wchar_t* event, const std::wstring& path, double position, double duration) {
    if (!ResourceMonitor{}.Enabled()) return;
    const wchar_t* format = L"unknown";
    for (auto ext : AudioFormats::Extensions) {
        if (PathUtil::HasExtension(path, ext.data())) {
            format = ext.data() + 1;
            break;
        }
    }
    wchar_t line[256]{};
    swprintf(line, 256, L"pid=%lu tick_ms=%llu event=%ls format=%ls position_s=%.3f duration_s=%.3f",
             GetCurrentProcessId(), GetTickCount64(), event, format, position, duration);
    WriteLine(line, L"\\playback.log");
}

void LogMediaTiming(double startup, double open, double firstRead, double source, unsigned long long started,
                    unsigned ordinal, bool opened) {
    wchar_t line[320]{};
    swprintf(line, 192, L"MF thread=%lu startup_ms=%.3f open_ms=%.3f first_block_ms=%.3f "
             L"pid=%lu source_ms=%.3f lifetime_ms=%llu request=%u opened=%d",
             GetCurrentThreadId(), startup, open, firstRead, GetCurrentProcessId(), source,
             GetTickCount64() - started, ordinal, int(opened));
    WriteLine(line, L"\\mf-timing.log");
}

void WriteLog(const wchar_t* format, ...) {
    wchar_t buf[1024];
    va_list args;
    va_start(args, format);
    vswprintf(buf, 1024, format, args);
    va_end(args);
    WriteLine(buf);
}

void Log(const wchar_t* format, ...) {
    wchar_t msg[512];
    va_list args;
    va_start(args, format);
    vswprintf(msg, 512, format, args);
    va_end(args);
    WriteLine(msg);
}


namespace {
bool UiTicks(unsigned long long& value) {
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) return false;
    auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    value = ticks(kernel) + ticks(user);
    return true;
}
}

namespace {
bool Marker(const wchar_t* file) {
#ifdef MUSICPLAYER_DIAGNOSTICS
    const DWORD attrs = GetFileAttributesW((GetExeDirectory() + file).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
#else
    (void)file;
    return false;
#endif
}
bool TraceRecord() {
    static const bool on = Marker(L"\\record-timing.enabled");
    return on;
}
bool ReadFaults(DWORD& count) {
    PROCESS_MEMORY_COUNTERS mem{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &mem, sizeof(mem))) return false;
    count = mem.PageFaultCount;
    return true;
}
}

bool RecordTiming::GdiButtons() {
    static const bool on = Marker(L"\\gdi-buttons.enabled");
    return on;
}
bool RecordTiming::WarmEnabled() {
    static const bool on = Marker(L"\\font-warmup.enabled");
    return on;
}
void RecordTiming::Lifecycle(const wchar_t* event, double ms) {
    if (!TraceRecord()) return;
    wchar_t line[256];
    swprintf(line, 256, L"pid=%lu tick_ms=%llu event=%ls elapsed_ms=%.3f gdi=%d warm=%d",
             GetCurrentProcessId(), GetTickCount64(), event, ms, int(GdiButtons()), int(WarmEnabled()));
    WriteLine(line, L"\\startup.log");
}

RecordTiming::RecordTiming(bool enter, bool enabled) : entering(enter), wallpaperEnabled(enabled) {
    if (!TraceRecord() || active) return;
    faultsValid = ReadFaults(faults);
    ioValid = GetProcessIoCounters(GetCurrentProcess(), &io);
    cpuValid = UiTicks(cpu);
    active = this;
    last = start = Clock::now();
}

RecordTiming::~RecordTiming() {
    if (active != this) return;
    Switch(other);
    active = nullptr;
    unsigned long long endCpu{};
    IO_COUNTERS end{};
    double used = cpuValid && UiTicks(endCpu) ? (endCpu - cpu) / 10000.0 : -1;
    bool valid = ioValid && GetProcessIoCounters(GetCurrentProcess(), &end);
    DWORD after{};
    const auto faultsDuring = faultsValid && ReadFaults(after) ? LONGLONG(after - faults) : -1LL;
    static unsigned enters = 0, leaves = 0;
    wchar_t line[512];
    swprintf(line, 512, L"pid=%lu event=%ls seq=%u wallpaper=%d total_ms=%.3f ui_cpu_ms=%.3f read_ops=%lld read_bytes=%lld write_bytes=%lld",
             GetCurrentProcessId(), entering ? L"enter" : L"leave", entering ? ++enters : ++leaves,
             int(wallpaperEnabled), std::chrono::duration<double,std::milli>(last-start).count(), used,
             valid ? LONGLONG(end.ReadOperationCount - io.ReadOperationCount) : -1LL,
             valid ? LONGLONG(end.ReadTransferCount - io.ReadTransferCount) : -1LL,
             valid ? LONGLONG(end.WriteTransferCount - io.WriteTransferCount) : -1LL);
    std::wstring row(line);
    swprintf(line, 512, L" fault_delta=%lld gdi=%d warm=%d tick_ms=%llu",
             faultsDuring, int(GdiButtons()), int(WarmEnabled()), GetTickCount64());
    row += line;
    static constexpr const wchar_t* names[] = {L"other",L"lyrics",L"layout",L"geometry",L"buffer",
        L"static",L"font",L"title",L"lyric_draw",L"record",L"symbol",L"bar_bg",L"wallpaper",
        L"bottom_bar",L"redraw",L"paint",L"focus",L"moves",L"page_layout",L"activate",L"disc",L"background"};
    static_assert(sizeof(names)/sizeof(*names) == count);
    for (int i = 0; i < count; ++i) {
        swprintf(line, 512, L" %ls_ms=%.3f", names[i], elapsed[i]);
        row += line;
    }
    static constexpr const wchar_t* parts[] = {L"family", L"font", L"format", L"brush", L"draw"};
    static_assert(sizeof(parts)/sizeof(*parts) == static_cast<int>(Part::Count));
    const auto& heading = textStats[static_cast<int>(TextTarget::Heading)];
    swprintf(line, 512, L" title_draw_us=%.1f artist_draw_us=%.1f", heading.titleUs, heading.artistUs);
    row += line;
    static constexpr const wchar_t* targets[] = {L"back", L"translate", L"heading"};
    static_assert(sizeof(targets)/sizeof(*targets) == static_cast<int>(TextTarget::Count));
    for (int i = 0; i < static_cast<int>(TextTarget::Count); ++i) {
        const auto& b = textStats[i];
        const auto name = targets[i];
        swprintf(line, 512, L" %ls_gdi_calls=%u", name, b.gdiCalls);
        row += line;
        swprintf(line, 512, L" %ls_calls=%u %ls_first_draw_us=%.1f", name, b.calls, name, b.firstDrawUs);
        row += line;
        for (int j = 0; j < static_cast<int>(Part::Count); ++j) {
            swprintf(line, 512, L" %ls_%ls_us=%.1f", name, parts[j], b.us[j]);
            row += line;
        }
    }
    WriteLine(row, L"\\record-timing.log");
}
