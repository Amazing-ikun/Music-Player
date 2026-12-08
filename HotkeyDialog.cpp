// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Dialogs.h"
#include "DialogHost.h"
#include "Hotkey.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int IDC_HOTKEY_FIRST_DISPLAY = 100;
constexpr int IDC_HOTKEY_FIRST_BUTTON  = 200;

struct HKDlgCtx {
    std::vector<HotkeyBinding> work;   // 对话框内部副本, 确定时才写回调用方
    HotkeyBinding* out = nullptr;
    int recording = -1;
    int count = 0;
    int result = 0;
};

LRESULT CALLBACK HotkeyDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CAPTURECHANGED) {
        HKDlgCtx* c = (HKDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
        if (c && c->recording >= 0) {
            int idx = c->recording;
            c->recording = -1;
            std::wstring ks = HotkeyToString(c->work[idx].vk, c->work[idx].mod);
            SetWindowTextW(GetDlgItem(hDlg, IDC_HOTKEY_FIRST_DISPLAY + idx), ks.c_str());
        }
        return 0;
    }
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_COMMAND) {
        int ctrlId = LOWORD(wp);
        HKDlgCtx* c = (HKDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
        if (!c) return DefWindowProcW(hDlg, msg, wp, lp);

        if (ctrlId >= IDC_HOTKEY_FIRST_BUTTON &&
            ctrlId < IDC_HOTKEY_FIRST_BUTTON + c->count) {
            int idx = ctrlId - IDC_HOTKEY_FIRST_BUTTON;
            c->recording = idx;
            SetWindowTextW(GetDlgItem(hDlg, IDC_HOTKEY_FIRST_DISPLAY + idx),
                           L"[按下新按键...]");
            SetCapture(hDlg);
            return 0;
        }
        if (ctrlId == 1 || ctrlId == IDOK) {
            if (c->out && c->count > 0)
                std::copy(c->work.begin(), c->work.end(), c->out);
            c->result = 1;
            DestroyWindow(hDlg);
            return 0;
        }
        if (ctrlId == 2 || ctrlId == IDCANCEL) {
            DestroyWindow(hDlg);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

// 录制按键: 在消息分派前拦截 WM_KEYDOWN
bool HotkeyMsgFilter(HWND hDlg, const MSG& msg) {
    if (msg.message != WM_KEYDOWN) return false;
    HKDlgCtx* c = (HKDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (!c || c->recording < 0 || c->recording >= c->count) return false;

    int mod = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mod |= MOD_CONTROL;
    if (GetAsyncKeyState(VK_MENU) & 0x8000)    mod |= MOD_ALT;
    int vk = (int)msg.wParam;
    if (vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT ||
        vk == VK_ESCAPE || vk == VK_RETURN) {
        return true;   // 消费修饰键/取消键, 不关闭对话框
    }
    if (mod == 0) mod = MOD_CONTROL;

    int idx = c->recording;
    c->work[idx].vk = vk;
    c->work[idx].mod = mod;
    std::wstring ks = HotkeyToString(vk, mod);
    SetWindowTextW(GetDlgItem(hDlg, IDC_HOTKEY_FIRST_DISPLAY + idx), ks.c_str());
    c->recording = -1;
    ReleaseCapture();
    return true;
}

}  // namespace

bool ShowHotkeyDialog(HINSTANCE hInst, HWND owner, HotkeyBinding* bindings, int count) {
    const wchar_t DLG_CLASS[] = L"HotkeyConfigDlg";
    constexpr int dlgW = 460;

    HKDlgCtx* ctx = new HKDlgCtx;
    ctx->work.assign(bindings, bindings + count);
    ctx->out = bindings;
    ctx->count = count;

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = L"配置快捷键";
    spec.proc = HotkeyDlgProc;
    spec.width = dlgW;
    spec.height = 350;
    spec.context = ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) { delete ctx; return false; }

    HFONT hGuiFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, NULL);

    int rowY = 20;
    for (int i = 0; i < count; i++) {
        wchar_t label[64];
        swprintf(label, 64, L"%ls:", ctx->work[i].actionName);
        CreateWindowExW(0, L"STATIC", label,
            WS_CHILD | WS_VISIBLE, 20, rowY, 140, 24, hDlg, NULL, hInst, NULL);

        std::wstring keyText = HotkeyToString(ctx->work[i].vk, ctx->work[i].mod);
        HWND hKey = CreateWindowExW(0, L"STATIC", keyText.c_str(),
            WS_CHILD | WS_VISIBLE | SS_CENTER | SS_SUNKEN,
            170, rowY, 200, 24, hDlg,
            (HMENU)(size_t)(IDC_HOTKEY_FIRST_DISPLAY + i), hInst, NULL);
        SendMessageW(hKey, WM_SETFONT, (WPARAM)hGuiFont, TRUE);

        CreateWindowExW(0, L"BUTTON", L"更改",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            380, rowY, 60, 24, hDlg,
            (HMENU)(size_t)(IDC_HOTKEY_FIRST_BUTTON + i), hInst, NULL);
        rowY += 32;
    }

    CreateWindowExW(0, L"STATIC", L"提示: 点击\"更改\"后按下新的按键组合",
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        20, rowY + 10, dlgW - 40, 20, hDlg, NULL, hInst, NULL);

    CreateWindowExW(0, L"BUTTON", L"确定",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dlgW / 2 - 110, rowY + 40, 90, 28, hDlg,
        (HMENU)(size_t)IDOK, hInst, NULL);
    CreateWindowExW(0, L"BUTTON", L"取消",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        dlgW / 2 + 20, rowY + 40, 90, 28, hDlg,
        (HMENU)(size_t)IDCANCEL, hInst, NULL);

    RunModalDialog(hDlg, owner, nullptr, HotkeyMsgFilter);

    bool ok = (ctx->result == 1);
    delete ctx;
    DeleteObject(hGuiFont);
    UnregisterDialogClass(hInst, DLG_CLASS);
    return ok;
}
