// SPDX-License-Identifier: GPL-3.0-only
#include "TrayController.h"
#include "Logger.h"
#include "Resource.h"
#include "SleepMenu.h"

#include <windows.h>

namespace {
const wchar_t kWindowTitle[] = L"本地音乐播放器";
}

std::wstring BuildTrayTip(const TrayNowPlaying& info) {
    if (!info.loaded || info.name.empty()) return kWindowTitle;
    return (info.playing ? L"正在播放: " : L"已暂停: ") + info.name;
}

void TrayController::Init(HINSTANCE hInst, HWND hwnd) {
    m_hInst = hInst;
    m_hwnd = hwnd;
    m_icon.SetTarget(hInst, hwnd);
    m_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");
    m_tip = BuildTrayTip(TrayNowPlaying{});
}

void TrayController::Add() {
    if (!m_icon.ReAdd(m_tip))
        Log(L"[托盘] 添加图标失败 (err=%lu)", m_icon.LastError());
    SetTimer(m_hwnd, TIMER_ID_TRAY_WATCHDOG, 5000, NULL);
}

void TrayController::Remove() {
    KillTimer(m_hwnd, TIMER_ID_TRAY_READD);
    KillTimer(m_hwnd, TIMER_ID_TRAY_WATCHDOG);
    m_icon.Remove();
}

void TrayController::UpdateNowPlaying(const TrayNowPlaying& info) {
    m_tip = BuildTrayTip(info);
    if (!m_icon.UpdateTip(m_tip))
        Log(L"[托盘] 更新提示失败 (added=%d err=%lu)",
            (int)m_icon.IsAdded(), m_icon.LastError());
}

void TrayController::HandleClick(LPARAM lp, const TrayMenuState& state) {
    if (LOWORD(lp) == WM_LBUTTONUP) {
        Restore();
    } else if (LOWORD(lp) == WM_RBUTTONDOWN) {
        ShowMenu(state);
    }
}

bool TrayController::HandleWindowMessage(UINT msg) {
    if (m_taskbarCreatedMsg != 0 && msg == m_taskbarCreatedMsg) {
        OnTaskbarCreated();
        return true;
    }
    return false;
}

bool TrayController::HandleTimer(UINT_PTR timerId) {
    if (timerId == TIMER_ID_TRAY_READD) {
        OnReaddTimer();
        return true;
    }
    if (timerId == TIMER_ID_TRAY_WATCHDOG) {
        OnWatchdog();
        return true;
    }
    return false;
}

void TrayController::Minimize() {
    ShowWindow(m_hwnd, SW_HIDE);
}

void TrayController::Restore() {
    ShowWindow(m_hwnd, SW_RESTORE);
    SetForegroundWindow(m_hwnd);
}

void TrayController::OnTaskbarCreated() {
    // 资源管理器重启后通知区尚未就绪, 立即 NIM_ADD 容易失败或被系统随后清除,
    // 故延迟重试。同一时间点的多次广播只启动一次重试定时器。
    if (m_readdActive) return;
    m_readdActive = true;
    m_readdAttempts = 0;
    WriteLog(L"TaskbarCreated 消息已收到, 开始延迟重加托盘图标");
    SetTimer(m_hwnd, TIMER_ID_TRAY_READD, 1500, NULL);
}

void TrayController::OnReaddTimer() {
    if (++m_readdAttempts >= 12) {
        KillTimer(m_hwnd, TIMER_ID_TRAY_READD);
        m_readdActive = false;
    }
    if (!m_icon.ReAdd(m_tip)) {
        Log(L"[托盘] 重启后重加图标失败 (尝试 %d, err=%lu)",
            m_readdAttempts, m_icon.LastError());
    }
}

void TrayController::OnWatchdog() {
    if (!m_icon.Reassert(m_tip)) {
        Log(L"[托盘] 心跳重断言失败 (added=%d err=%lu)",
            (int)m_icon.IsAdded(), m_icon.LastError());
    }
}

void TrayController::ShowMenu(const TrayMenuState& state) {
    HMENU popup = CreatePopupMenu();
    AppendMenuW(popup, MF_STRING, ID_TRAY_PREV, L"上一首");
    AppendMenuW(popup, MF_STRING, ID_TRAY_NEXT, L"下一首");
    AppendMenuW(popup, MF_SEPARATOR, 0, NULL);
    AppendMenuW(popup, MF_STRING, ID_TRAY_PLAYPAUSE,
        state.playing ? L"暂停" : L"播放");
    AppendMenuW(popup, MF_SEPARATOR, 0, NULL);

    HMENU modeSub = CreatePopupMenu();
    AppendMenuW(modeSub,
        MF_STRING | (state.mode == PlayMode::Sequential ? MF_CHECKED : MF_UNCHECKED),
        ID_PLAY_SEQUENTIAL, L"顺序播放");
    AppendMenuW(modeSub,
        MF_STRING | (state.mode == PlayMode::RepeatOne ? MF_CHECKED : MF_UNCHECKED),
        ID_PLAY_REPEATONE, L"单曲循环");
    AppendMenuW(modeSub,
        MF_STRING | (state.mode == PlayMode::Shuffle ? MF_CHECKED : MF_UNCHECKED),
        ID_PLAY_SHUFFLE, L"随机播放");
    AppendMenuW(popup, MF_POPUP, (UINT_PTR)modeSub, L"播放模式");
    AppendSleepMenu(popup);

    AppendMenuW(popup, MF_SEPARATOR, 0, NULL);
    AppendMenuW(popup, MF_STRING, ID_TRAY_RESTORE, L"显示窗口");
    AppendMenuW(popup, MF_STRING, ID_TRAY_MINIMIZE, L"最小化到托盘");
    AppendMenuW(popup,
        MF_STRING | (state.lyricsVisible ? MF_CHECKED : MF_UNCHECKED),
        ID_SETTINGS_LYRICS,
        state.lyricsVisible ? L"关闭桌面歌词" : L"开启桌面歌词");
    AppendMenuW(popup, MF_SEPARATOR, 0, NULL);
    AppendMenuW(popup, MF_STRING, ID_TRAY_EXIT, L"退出");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(m_hwnd);
    TrackPopupMenu(popup, TPM_RIGHTBUTTON, pt.x, pt.y, 0, m_hwnd, NULL);
    DestroyMenu(popup);
}
