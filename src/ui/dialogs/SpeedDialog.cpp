// SPDX-License-Identifier: GPL-3.0-only
#include "Dialogs.h"
#include "SleepTimer.h"
#include "DialogHost.h"
#include "DialogUi.h"

#include <windows.h>
#include <cstdlib>

namespace {

constexpr int IDC_NUMBER_EDIT = 500;

struct NumberCtx {
    bool minutes = false;
    double* out = nullptr;
    HFONT font = nullptr;
    HFONT titleFont = nullptr;
    HFONT smallFont = nullptr;
    HWND edit = nullptr;
    HWND err = nullptr;
};

bool ParseSpeed(HWND edit, double& val) {
    wchar_t buf[32]{};
    GetWindowTextW(edit, buf, 32);
    wchar_t* end = nullptr;
    double v = wcstod(buf, &end);
    if (end == buf) return false;
    while (*end == L' ' || *end == L'\t') ++end;
    if (*end != L'\0') return false;
    if (v < 0.1 || v > 10.0) return false;
    val = v;
    return true;
}

LRESULT CALLBACK NumberInputDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = (NumberCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) {
        DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        EndPaint(hDlg, &ps);
        return 0;
    }
    if (msg == Theme::kMsgThemeChanged) {
        RedrawWindow(hDlg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORBTN) {
        if (HBRUSH br = DialogUi::HandleCtlColor(msg, wp, lp)) return (LRESULT)br;
    }
    if (msg == WM_DRAWITEM) {
        auto* d = (DRAWITEMSTRUCT*)lp;
        if (d && d->CtlType == ODT_BUTTON) {
            DialogUi::DrawButton(*d);
            return TRUE;
        }
    }
    if (!ctx) return DefWindowProcW(hDlg, msg, wp, lp);
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_NCDESTROY) {
        DialogUi::DestroyFont(ctx->font);
        DialogUi::DestroyFont(ctx->titleFont);
        DialogUi::DestroyFont(ctx->smallFont);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) {
            double val = 0;
            if (ctx->minutes) {
                wchar_t text[32]{};
                GetWindowTextW(ctx->edit, text, 32);
                val = SleepTimer::ParseMinutes(text);
            }
            if (ctx->minutes ? !val : !ParseSpeed(ctx->edit, val)) {
                SetWindowTextW(ctx->err, ctx->minutes ? L"请输入 1 至 1440 的整数" : L"请输入 0.1 ~ 10.0 之间的数值");
                DialogUi::SetTextRole(ctx->err, DialogUi::RoleDanger);
                InvalidateRect(ctx->err, nullptr, TRUE);
                SetFocus(ctx->edit);
                SendMessageW(ctx->edit, EM_SETSEL, 0, -1);
                return 0;
            }
            if (ctx->out) *ctx->out = val;
            DestroyWindow(hDlg);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
        if (id == IDC_NUMBER_EDIT && HIWORD(wp) == EN_CHANGE) {
            SetWindowTextW(ctx->err, ctx->minutes ? L"范围 1 至 1440 分钟" : L"范围 0.1 ~ 10.0，例如 1.25");
            DialogUi::SetTextRole(ctx->err, DialogUi::RoleSecondary);
            InvalidateRect(ctx->err, nullptr, TRUE);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

}  // namespace

static double ShowNumberInput(HINSTANCE hInst, HWND owner, double current, bool minutes) {
    const wchar_t* DLG_CLASS = minutes ? L"SleepMinutesDlg" : L"SpeedInputDlg";
    constexpr int clientW = 360, clientH = 190;

    double result = -1.0;
    NumberCtx ctx;
    ctx.minutes = minutes;
    ctx.out = &result;
    ctx.font = DialogUi::CreateFontPx(14);
    ctx.titleFont = DialogUi::CreateFontPx(18, true);
    ctx.smallFont = DialogUi::CreateFontPx(12);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = minutes ? L"定时停止播放" : L"自定义倍速";
    spec.proc = NumberInputDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = &ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(ctx.font);
        DialogUi::DestroyFont(ctx.titleFont);
        DialogUi::DestroyFont(ctx.smallFont);
        return -1.0;
    }

    HWND title = CreateWindowExW(0, L"STATIC", minutes ? L"倒计时（分钟）" : L"输入倍速", WS_CHILD | WS_VISIBLE,
                                 20, 16, 300, 26, hDlg, nullptr, hInst, nullptr);
    SendMessageW(title, WM_SETFONT, (WPARAM)ctx.titleFont, TRUE);
    DialogUi::SetTextRole(title, DialogUi::RolePrimary);

    HWND desc = CreateWindowExW(0, L"STATIC", minutes ? L"到时暂停播放，暂停或切歌不重置倒计时。" : L"倍速范围 0.1 ~ 10.0（1.0 为原速）", WS_CHILD | WS_VISIBLE,
                                20, 46, 320, 20, hDlg, nullptr, hInst, nullptr);
    SendMessageW(desc, WM_SETFONT, (WPARAM)ctx.smallFont, TRUE);
    DialogUi::SetTextRole(desc, DialogUi::RoleSecondary);

    wchar_t cur[32];
    swprintf(cur, 32, minutes ? L"%.0f" : L"%.2g", current);
    ctx.edit = CreateWindowExW(0, L"EDIT", cur,
                               WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER | ES_AUTOHSCROLL,
                               20, 76, 320, 32, hDlg, (HMENU)(INT_PTR)IDC_NUMBER_EDIT, hInst, nullptr);
    SendMessageW(ctx.edit, WM_SETFONT, (WPARAM)ctx.font, TRUE);
    SendMessageW(ctx.edit, EM_SETLIMITTEXT, 8, 0);
    DialogUi::AttachEdit(ctx.edit);

    ctx.err = CreateWindowExW(0, L"STATIC", minutes ? L"范围 1 至 1440 分钟" : L"范围 0.1 ~ 10.0，例如 1.25", WS_CHILD | WS_VISIBLE,
                              20, 114, 320, 18, hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx.err, WM_SETFONT, (WPARAM)ctx.smallFont, TRUE);
    DialogUi::SetTextRole(ctx.err, DialogUi::RoleSecondary);

    DialogUi::CreateButton(hDlg, hInst, L"确定", IDOK, clientW - 20 - 96 - 12 - 96, 142, 96, 34,
                           DialogUi::KindPush, ctx.font, DialogUi::kFlagPrimary);
    DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL, clientW - 20 - 96, 142, 96, 34,
                           DialogUi::KindPush, ctx.font);

    SetFocus(ctx.edit);
    SendMessageW(ctx.edit, EM_SETSEL, 0, -1);
    InitDialogDpi(hDlg);
    RunModalDialog(hDlg, owner);
    UnregisterDialogClass(hInst, DLG_CLASS);
    return result;
}

double ShowSpeedInputDialog(HINSTANCE instance, HWND owner, double current) {
    return ShowNumberInput(instance, owner, current, false);
}

unsigned ShowSleepMinutesDialog(HINSTANCE instance, HWND owner, unsigned current) {
    double value = ShowNumberInput(instance, owner, current, true);
    return value > 0 ? unsigned(value) : 0;
}
