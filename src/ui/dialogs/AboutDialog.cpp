// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "UiDpi.h"
#include "Dialogs.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "Resource.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>

namespace {

const int ABOUT_MIN_W = 460;
const int ABOUT_MIN_H = 420;
const int ABOUT_MAX_W = 900;
const int ABOUT_MAX_H = 720;

struct AboutCtx {
    HWND hDlg = nullptr;
    HFONT hGuiFont = nullptr;
    HFONT hTitleFont = nullptr;
    HFONT hSectionFont = nullptr;
    HWND hIcon = nullptr;
    HICON iconHandle = nullptr;
    HWND hTitle = nullptr;
    HWND hVersion = nullptr;
    HWND hChangelogLabel = nullptr;
    HWND hChangelog = nullptr;
    HWND hClose = nullptr;
};

LRESULT CALLBACK ChangelogEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, ChangelogEditProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        HWND hDlg = GetParent(h);
        if (hDlg) PostMessageW(hDlg, WM_CLOSE, 0, 0);
        return 0;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

void LayoutAboutControls(AboutCtx* ctx) {
    if (!ctx->hChangelog || !ctx->hDlg) return;
    RECT cr{};
    GetClientRect(ctx->hDlg, &cr);
    auto px = UiDpi::For(ctx->hDlg);
    int clientW = px.logical(cr.right), clientH = px.logical(cr.bottom);
    const int marginX = 24;
    const int btnW = 96, btnH = 34;

    MoveDialogControl(ctx->hIcon, marginX, 20, 48, 48, TRUE);
    MoveDialogControl(ctx->hTitle, marginX + 64, 16, std::max(100, (int)clientW - marginX * 2 - 64), 32, TRUE);
    MoveDialogControl(ctx->hVersion, marginX + 64, 48, std::max(100, (int)clientW - marginX * 2 - 64), 22, TRUE);
    MoveDialogControl(ctx->hChangelogLabel, marginX, 106, 200, 24, TRUE);

    int editY = 136;
    int btnY = clientH - 20 - btnH;
    int editH = std::max(80, btnY - 14 - editY);
    MoveDialogControl(ctx->hChangelog, marginX, editY, std::max(120, clientW - marginX * 2), editH, TRUE);
    MoveDialogControl(ctx->hClose, clientW - marginX - btnW, btnY, btnW, btnH, TRUE);

    // 编辑框内部格式矩形对齐到整行, 避免底部裁切半行
    HDC dc = GetDC(ctx->hChangelog);
    HFONT font = (HFONT)SendMessageW(ctx->hChangelog, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    if (old) SelectObject(dc, old);
    ReleaseDC(ctx->hChangelog, dc);
    int lineH = std::max(1, (int)tm.tmHeight);
    RECT fmt{8, 8, 8, 8};
    SendMessageW(ctx->hChangelog, EM_GETRECT, 0, (LPARAM)&fmt);
    fmt.top = 8;
    fmt.left = 10;
    fmt.right = (LONG)std::max((int)fmt.left + 10, px(clientW - marginX * 2 - 10));
    fmt.bottom = fmt.top + ((px(editH) - 16) / lineH) * lineH;
    SendMessageW(ctx->hChangelog, EM_SETRECT, 0, (LPARAM)&fmt);
    InvalidateRect(ctx->hChangelog, nullptr, TRUE);
}

LRESULT CALLBACK AboutDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = (AboutCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_GETMINMAXINFO) {
        auto* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = UiDpi::For(hDlg)(ABOUT_MIN_W);
        mmi->ptMinTrackSize.y = UiDpi::For(hDlg)(ABOUT_MIN_H);
        mmi->ptMaxTrackSize.x = UiDpi::For(hDlg)(ABOUT_MAX_W);
        mmi->ptMaxTrackSize.y = UiDpi::For(hDlg)(ABOUT_MAX_H);
        return 0;
    }
    if (msg == WM_SIZE && ctx) {
        LayoutAboutControls(ctx);
        return 0;
    }
    if (msg == WM_ERASEBKGND) {
        DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        const auto& p = Theme::Current();
        RECT cr{};
        GetClientRect(hDlg, &cr);
        const auto px = UiDpi::For(hDlg);
        HBRUSH br = CreateSolidBrush(p.divider);
        RECT line{px(24), px(92), cr.right - px(24), px(93)};
        FillRect(dc, &line, br);
        DeleteObject(br);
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
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        DestroyWindow(hDlg);
        return 0;
    }
    if (msg == WM_DESTROY) {
        HWND hOwner = GetWindow(hDlg, GW_OWNER);
        if (hOwner && IsWindow(hOwner))
            PostMessage(hOwner, WM_APP_BRING_TO_TOP, 0, 0);
        if (ctx) {
            if (ctx->hIcon) {
                SendMessageW(ctx->hIcon, STM_SETICON, 0, 0);
                if (ctx->iconHandle) DestroyIcon(ctx->iconHandle);
                ctx->iconHandle = nullptr;
            }
            DialogUi::DestroyFont(ctx->hGuiFont);
            DialogUi::DestroyFont(ctx->hTitleFont);
            DialogUi::DestroyFont(ctx->hSectionFont);
            delete ctx;
            SetWindowLongPtrW(hDlg, GWLP_USERDATA, 0);
        }
        return 0;
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

void AddStatic(HWND dlg, const wchar_t* text, HFONT font, int role = DialogUi::RolePrimary) {
    HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                             0, 0, 0, 0, dlg, nullptr, nullptr, nullptr);
    if (font) SendMessageW(s, WM_SETFONT, (WPARAM)font, TRUE);
    DialogUi::SetTextRole(s, role);
}

}  // namespace

void ShowAboutDialog(HINSTANCE hInst, HWND owner, const wchar_t* version,
                     const wchar_t* changelog) {
    const wchar_t ABOUT_CLASS[] = L"AboutWindow";

    auto* ctx = new AboutCtx();
    ctx->hGuiFont = DialogUi::CreateFontPx(14);
    ctx->hTitleFont = DialogUi::CreateFontPx(22, true);
    ctx->hSectionFont = DialogUi::CreateFontPx(14, true);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = ABOUT_CLASS;
    spec.title = L"关于 MusicPlayer";
    spec.proc = AboutDlgProc;
    spec.width = ABOUT_MIN_W;
    spec.height = ABOUT_MIN_H;
    spec.style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_VISIBLE;
    spec.icon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    spec.context = ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(ctx->hGuiFont);
        DialogUi::DestroyFont(ctx->hTitleFont);
        DialogUi::DestroyFont(ctx->hSectionFont);
        delete ctx;
        return;
    }
    ctx->hDlg = hDlg;

    ctx->hIcon = CreateWindowExW(0, L"STATIC", nullptr,
                                 WS_CHILD | WS_VISIBLE | SS_ICON,
                                 0, 0, 0, 0, hDlg, nullptr, hInst, nullptr);
    HICON icon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                   48, 48, LR_DEFAULTCOLOR);
    if (icon) {
        ctx->iconHandle = icon;
        SendMessageW(ctx->hIcon, STM_SETICON, (WPARAM)icon, 0);
    }

    ctx->hTitle = CreateWindowExW(0, L"STATIC", L"MusicPlayer", WS_CHILD | WS_VISIBLE,
                                  0, 0, 0, 0, hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx->hTitle, WM_SETFONT, (WPARAM)ctx->hTitleFont, TRUE);
    DialogUi::SetTextRole(ctx->hTitle, DialogUi::RolePrimary);

    wchar_t verBuf[96];
    swprintf(verBuf, 96, L"版本 %ls", version ? version : L"");
    ctx->hVersion = CreateWindowExW(0, L"STATIC", verBuf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                    0, 0, 0, 0, hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx->hVersion, WM_SETFONT, (WPARAM)ctx->hGuiFont, TRUE);
    DialogUi::SetTextRole(ctx->hVersion, DialogUi::RoleSecondary);

    ctx->hChangelogLabel = CreateWindowExW(0, L"STATIC", L"更新历史", WS_CHILD | WS_VISIBLE,
                                           0, 0, 0, 0, hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx->hChangelogLabel, WM_SETFONT, (WPARAM)ctx->hSectionFont, TRUE);
    DialogUi::SetTextRole(ctx->hChangelogLabel, DialogUi::RolePrimary);

    ctx->hChangelog = CreateWindowExW(0, L"EDIT", changelog ? changelog : L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_MULTILINE | ES_READONLY |
        ES_AUTOVSCROLL | WS_VSCROLL | ES_LEFT,
        0, 0, 0, 0, hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx->hChangelog, WM_SETFONT, (WPARAM)ctx->hGuiFont, TRUE);
    SendMessageW(ctx->hChangelog, EM_SETSEL, 0, 0);
    DialogUi::AttachEdit(ctx->hChangelog);
    SetWindowSubclass(ctx->hChangelog, ChangelogEditProc, 0x4142, 0);

    ctx->hClose = DialogUi::CreateButton(hDlg, hInst, L"关闭", IDCANCEL, 0, 0, 96, 34,
                                         DialogUi::KindPush, ctx->hGuiFont,
                                         DialogUi::kFlagPrimary);

    InitDialogDpi(hDlg, true);
    LayoutAboutControls(ctx);
    ShowWindow(hDlg, SW_SHOW);
    UpdateWindow(hDlg);
}
