// SPDX-License-Identifier: GPL-3.0-only
#include "DialogHost.h"
#include "DialogUi.h"
#include "Resource.h"
#include <algorithm>
#include <commctrl.h>
#include <windowsx.h>
#include <vector>
#include "UiDpi.h"

namespace {
// A second click can land on the owner's caption after the first window disappears.
struct CaptionClose {
    HWND owner{};
    DWORD time{};
    POINT point{};
};
thread_local CaptionClose lastClose;

bool IsCloseClick(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCLBUTTONDOWN || msg == WM_NCLBUTTONDBLCLK) return wp == HTCLOSE;
    return msg == WM_SYSCOMMAND && (wp & 0xfff0) == SC_CLOSE && lp != 0 && lp != -1;
}

RECT WorkArea(HWND owner) {
    MONITORINFO info{sizeof(info)};
    if (GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &info))
        return info.rcWork;
    return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

struct DialogScale {
    struct Control {
        HWND hwnd;
        RECT design;
        HFONT original;
        HFONT scaled = nullptr;
    };
    bool dynamic;
    int contentHeight;
    std::vector<Control> controls;

    void Apply(HWND dlg, UiDpi px) {
        for (auto& item : controls) {
            LOGFONTW lf{};
            if (item.original && GetObjectW(item.original, sizeof(lf), &lf)) {
                lf.lfHeight = px(lf.lfHeight);
                HFONT font = CreateFontIndirectW(&lf);
                if (font) {
                    SendMessageW(item.hwnd, WM_SETFONT, (WPARAM)font, FALSE);
                    if (item.scaled) DeleteObject(item.scaled);
                    item.scaled = font;
                }
            }
            if (!dynamic) {
                RECT r = px.rect(item.design);
                MoveWindow(item.hwnd, r.left, r.top, r.right-r.left, r.bottom-r.top, FALSE);
            }
        }
        if (contentHeight) DialogUi::EnableDialogScroll(dlg, px(contentHeight));
        RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
    }
    ~DialogScale() {
        for (auto& item : controls) if (item.scaled) DeleteObject(item.scaled);
    }
};

LRESULT CALLBACK DialogDpiProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    if (IsCloseClick(msg, wp, lp)) {
        if (IsRepeatedCaptionClose(h, msg, wp, lp)) return 0;
        CaptionClose click{GetWindow(h, GW_OWNER), DWORD(GetMessageTime()),
                           {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}};
        auto result = DefSubclassProc(h, msg, wp, lp);
        // The caption tracking loop can be cancelled by dragging off the button.
        if (!IsWindow(h)) lastClose = click;
        return result;
    }
    auto* state = reinterpret_cast<DialogScale*>(data);
    if (msg == WM_DPICHANGED) {
        RECT r = *reinterpret_cast<RECT*>(lp);
        MONITORINFO monitor{sizeof(monitor)};
        RECT work = GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &monitor)
                  ? monitor.rcWork : WorkArea(h);
        int w = std::min(r.right-r.left, work.right-work.left);
        int height = std::min(r.bottom-r.top, work.bottom-work.top);
        SetWindowPos(h, nullptr, std::clamp(r.left, work.left, work.right-w),
                     std::clamp(r.top, work.top, work.bottom-height), w, height,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        state->Apply(h, UiDpi(HIWORD(wp)));
        if (state->dynamic) {
            RECT rc{};
            GetClientRect(h, &rc);
            SendMessageW(h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
        }
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, DialogDpiProc, id);
        delete state;
    }
    return DefSubclassProc(h, msg, wp, lp);
}
}

bool IsRepeatedCaptionClose(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (!IsCloseClick(msg, wp, lp) || lastClose.owner != window) return false;
    auto previous = lastClose;
    lastClose = {};
    return DWORD(GetMessageTime()) - previous.time <= GetDoubleClickTime() &&
           std::abs(GET_X_LPARAM(lp) - previous.point.x) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
           std::abs(GET_Y_LPARAM(lp) - previous.point.y) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2;
}

void CloseModelessDialog(HWND dialog) {
    HWND owner = GetWindow(dialog, GW_OWNER);
    if (GetActiveWindow() == dialog && IsWindowVisible(owner) &&
        IsWindowEnabled(owner) && !IsIconic(owner))
        SetActiveWindow(owner);
    DestroyWindow(dialog);
}

void InitDialogDpi(HWND dlg, bool dynamicLayout, int contentHeight) {
    auto* state = new DialogScale{dynamicLayout, contentHeight, {}};
    for (HWND h = GetWindow(dlg, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        RECT r{};
        GetWindowRect(h, &r);
        MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&r), 2);
        state->controls.push_back({h, r, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0)});
    }
    if (!SetWindowSubclass(dlg, DialogDpiProc, 1, (DWORD_PTR)state)) {
        delete state;
        return;
    }
    state->Apply(dlg, UiDpi::For(dlg));
}

void MoveDialogControl(HWND child, int x, int y, int w, int h, BOOL repaint) {
    RECT r = UiDpi::For(GetParent(child)).rect({x, y, x+w, y+h});
    MoveWindow(child, r.left, r.top, r.right-r.left, r.bottom-r.top, repaint);
}

HWND CreateDialogWindow(const DialogWindowSpec& spec) {
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = spec.proc;
    wc.hInstance     = spec.hInst;
    wc.hIcon         = spec.icon ? spec.icon : LoadIconW(spec.hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    if (!wc.hIcon) wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = nullptr;   // 各对话框自绘主题背景, 避免白色闪烁
    wc.lpszClassName = spec.className;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return nullptr;

    RECT work = WorkArea(spec.owner);
    UiDpi px = UiDpi::For(spec.owner);
    int availW = work.right - work.left;
    int availH = work.bottom - work.top;
    // Most callers already added the non-client margins at system DPI.
    RECT border{};
    AdjustWindowRectEx(&border, spec.style, FALSE, 0);
    RECT frame{0, 0, px(spec.width - (border.right-border.left)),
                      px(spec.height - (border.bottom-border.top))};
    using Adjust = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    auto adjust = reinterpret_cast<Adjust>(GetProcAddress(GetModuleHandleW(L"user32"), "AdjustWindowRectExForDpi"));
    if (adjust) adjust(&frame, spec.style, FALSE, 0, px.value);
    else AdjustWindowRectEx(&frame, spec.style, FALSE, 0);
    int winW = frame.right-frame.left, winH = frame.bottom-frame.top;
    if (winW > availW - 8) winW = std::max(200, availW - 8);
    if (winH > availH - 8) winH = std::max(160, availH - 8);
    int x = work.left + (availW - winW) / 2;
    int y = work.top + (availH - winH) / 2;

    HWND hDlg = CreateWindowExW(0, spec.className, spec.title, spec.style,
                                x, y, winW, winH,
                                spec.owner, NULL, spec.hInst, NULL);
    if (!hDlg) return nullptr;

    SetPropW(hDlg, L"MusicPlayerThemedDialog", (HANDLE)1);
    if (spec.context)
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, (LONG_PTR)spec.context);
    return hDlg;
}

void UnregisterDialogClass(HINSTANCE hInst, const wchar_t* className) {
    UnregisterClassW(className, hInst);
}

void CloseModalDialog(HWND hDlg) {
    // Let Windows activate the owner directly when the active dialog disappears.
    if (HWND owner = GetWindow(hDlg, GW_OWNER))
        EnableWindow(owner, TRUE);
    DestroyWindow(hDlg);
}

void RunModalDialog(HWND hDlg, HWND owner, HWND alsoDisable,
                    DialogMsgFilter filter) {
    if (owner) EnableWindow(owner, FALSE);
    if (alsoDisable) EnableWindow(alsoDisable, FALSE);

    MSG msg;
    while (IsWindow(hDlg) && GetMessageW(&msg, NULL, 0, 0)) {
        if (filter && filter(hDlg, msg)) continue;
        if (DialogUi::FilterDialogKey(hDlg, msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (alsoDisable) EnableWindow(alsoDisable, TRUE);
    if (owner && IsWindow(owner) && !IsWindowEnabled(owner)) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
}
