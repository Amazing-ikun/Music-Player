// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Logger.h"
#include "TextFile.h"

#include <windows.h>
#include <cstdarg>
#include <ctime>
#include <mutex>
#include <string>

namespace {

std::mutex g_logMutex;

// 落盘一行, 不把消息本身当作格式串, 避免消息中的 '%' 触发未定义行为
void WriteLine(const std::wstring& message) {
    std::lock_guard<std::mutex> lock(g_logMutex);

    std::wstring filePath = GetExeDirectory() + L"\\.error.log";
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
