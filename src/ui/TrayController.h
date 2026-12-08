// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>
#include <string>

#include "PlayMode.h"
#include "TrayIcon.h"

// 托盘提示所需的当前播放信息 (由宿主解析好名称)
struct TrayNowPlaying {
    bool loaded = false;
    bool playing = false;
    std::wstring name;
};

// 托盘右键菜单所需的界面状态
struct TrayMenuState {
    bool playing = false;
    PlayMode mode = PlayMode::Sequential;
    bool lyricsVisible = false;
};

// 纯函数: 便于单元测试
std::wstring BuildTrayTip(const TrayNowPlaying& info);

// ============================================
// 托盘策略层
// ============================================
// 职责: 托盘图标生命周期、提示文字、右键菜单、TaskbarCreated 重加策略、
//       看门狗心跳与重加定时器。
// TrayIcon 只负责 NOTIFYICONDATA 原语。
class TrayController {
public:
    void Init(HINSTANCE hInst, HWND hwnd);
    void Add();
    void Remove();

    // 更新提示文字 (宿主在换歌/播放/暂停等状态变化时调用)
    void UpdateNowPlaying(const TrayNowPlaying& info);

    // 托盘回调消息: WM_LBUTTONUP 恢复窗口, WM_RBUTTONDOWN 弹菜单
    void HandleClick(LPARAM lp, const TrayMenuState& state);

    // 处理 TaskbarCreated; 返回 true 表示已消费
    bool HandleWindowMessage(UINT msg);

    // 处理托盘相关定时器; 返回 true 表示已消费
    bool HandleTimer(UINT_PTR timerId);

    void Minimize();
    void Restore();

private:
    void OnTaskbarCreated();
    void OnReaddTimer();
    void OnWatchdog();
    void ShowMenu(const TrayMenuState& state);

    HINSTANCE m_hInst = nullptr;
    HWND m_hwnd = nullptr;
    TrayIcon m_icon;
    UINT m_taskbarCreatedMsg = 0;
    UINT m_readdAttempts = 0;
    bool m_readdActive = false;
    std::wstring m_tip;
};
