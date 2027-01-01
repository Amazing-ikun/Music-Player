// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>

// 统一日志: 追加写入 exe 同目录的 .error.log (UTF-8, 空文件先写 BOM)。
// 线程安全; 可供所有模块使用。
void WriteLog(const wchar_t* format, ...);
void LogArtworkTiming(unsigned long long id, bool cached, bool found, double embedded, double shell, double total);
void LogPlaybackEvent(const wchar_t* event, const std::wstring& path, double position, double duration);
// 每进程前 64 次完整记录，此后保留失败和任一阶段达到 50 ms 的请求。
inline bool KeepMediaTiming(unsigned ordinal, bool opened, double startup, double open, double first) {
    return ordinal <= 64 || !opened || startup >= 50 || open >= 50 || first >= 50;
}
void LogMediaTiming(double startup, double open, double firstRead, double source, unsigned long long started, unsigned ordinal, bool opened);
void Log(const wchar_t* format, ...);
