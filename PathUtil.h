// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <string>

// 路径与文件名处理的共用实现。
// 之前 main.cpp / Dialogs.cpp / LyricsController.cpp / AudioEngine.cpp 各有一份。
namespace PathUtil {

// 显示名: 取文件名; 去掉 .mp3/.flac/.wav 扩展名(大小写不敏感), 其它扩展名保留
std::wstring DisplayName(const std::wstring& path);

// 文件名去目录、去任意扩展名 (保留中间的点, 如 "a.b.mp3" -> "a.b")
std::wstring BaseNameNoExt(const std::wstring& path);

// 扩展名比较: path 的最后一个扩展名与 ext 相同(大小写不敏感)
bool HasExtension(const std::wstring& path, const wchar_t* ext);

}  // namespace PathUtil
