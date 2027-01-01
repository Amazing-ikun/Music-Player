// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <string>

// 调用线程需已初始化 COM。由调用方通过 DeleteObject 释放。
HBITMAP LoadEmbeddedCover(const std::wstring& path, UINT maxSide);
