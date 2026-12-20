// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include "Theme.h"
#include "WallpaperCrop.h"

// 壁纸构图调整窗口 (模态, 拥有者为个性化窗口)
// sourcePath 为可读取的图片 (暂存图或已导入资源); state 为输入/输出取景状态。
// getTarget 返回主窗口实际壁纸目标区域尺寸与播放栏高度。
bool ShowWallpaperAdjustDialog(HINSTANCE hInst, HWND owner,
                               const std::wstring& sourcePath,
                               const Theme::Prefs& draft,
                               const std::function<bool(int&, int&, int&)>& getTarget,
                               WallpaperCrop::State& state);
