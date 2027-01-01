// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include "Resource.h"

// The parent menu owns its own copy, including transient tray popups.
inline void AppendSleepMenu(HMENU parent) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING | MF_GRAYED, ID_SLEEP_STATUS, L"未设置定时");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_SLEEP_15, L"15 分钟后");
    AppendMenuW(menu, MF_STRING, ID_SLEEP_30, L"30 分钟后");
    AppendMenuW(menu, MF_STRING, ID_SLEEP_60, L"60 分钟后");
    AppendMenuW(menu, MF_STRING, ID_SLEEP_CUSTOM, L"自定义时间…");
    AppendMenuW(menu, MF_STRING, ID_SLEEP_TRACK, L"当前歌曲播完暂停");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_SLEEP_CANCEL, L"取消定时");
    if (!AppendMenuW(parent, MF_POPUP, (UINT_PTR)menu, L"定时停止播放")) DestroyMenu(menu);
}
