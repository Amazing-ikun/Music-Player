// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>

// ============================================
// 对话框共用脚手架
// ============================================
// 统一注册窗口类、居中建窗、设置 GWLP_USERDATA，以及模态消息循环
// 的 owner 禁用/恢复。各对话框只保留自己的控件与事件处理。

struct DialogWindowSpec {
    HINSTANCE hInst = nullptr;
    HWND owner = nullptr;
    const wchar_t* className = nullptr;
    const wchar_t* title = nullptr;
    WNDPROC proc = nullptr;
    int width = 0;
    int height = 0;
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    HICON icon = nullptr;        // nullptr → IDI_APPLICATION
    void* context = nullptr;     // 写入 GWLP_USERDATA
};

// Call once after creating controls, before showing or entering the modal loop.
void InitDialogDpi(HWND dialog, bool dynamicLayout = false, int contentHeight = 0);
void MoveDialogControl(HWND child, int x, int y, int w, int h, BOOL repaint);

HWND CreateDialogWindow(const DialogWindowSpec& spec);
void UnregisterDialogClass(HINSTANCE hInst, const wchar_t* className);
bool IsRepeatedCaptionClose(HWND window, UINT msg, WPARAM wp, LPARAM lp);
void CloseModelessDialog(HWND dialog);

// 模态消息循环: 禁用 owner(和可选 alsoDisable), 直到对话框销毁, 然后恢复。
// filter 返回 true 表示该消息已被消费, 不再 Translate/Dispatch。
using DialogMsgFilter = bool (*)(HWND hDlg, const MSG& msg);
void CloseModalDialog(HWND hDlg);
void RunModalDialog(HWND hDlg, HWND owner, HWND alsoDisable = nullptr,
                    DialogMsgFilter filter = nullptr);
