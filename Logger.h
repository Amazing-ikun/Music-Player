// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once

// 统一日志: 追加写入 exe 同目录的 .error.log (UTF-8, 空文件先写 BOM)。
// 线程安全; 可供所有模块使用。
void WriteLog(const wchar_t* format, ...);
void Log(const wchar_t* format, ...);
