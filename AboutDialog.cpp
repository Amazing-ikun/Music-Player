// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Dialogs.h"
#include "DialogHost.h"
#include "Resource.h"

#include <windows.h>
#include <cstdio>

namespace {

const int ABOUT_MIN_W = 420;
const int ABOUT_MIN_H = 380;
const int ABOUT_MAX_W = 800;
const int ABOUT_MAX_H = 640;

struct AboutCtx {
    HWND hDlg;
    HFONT hGuiFont;
    HFONT hTitleFont;
    HWND hTitle;
    HWND hVersion;
    HWND hChangelogLabel;
    HWND hChangelog;
    HWND hClose;
    int lineH;
};

void LayoutAboutControls(AboutCtx* ctx) {
    if (!ctx->hChangelog) return;
    RECT cr;
    GetClientRect(ctx->hDlg, &cr);
    int clientW = cr.right, clientH = cr.bottom;

    const int marginX = 20, gap = 12;
    const int btnW = 80, btnH = 28;
    int btnY = clientH - btnH - gap;
    int editY = 95;
    int editH = btnY - gap - editY;

    MoveWindow(ctx->hTitle, marginX, 15, clientW - marginX * 2, 28, TRUE);
    MoveWindow(ctx->hVersion, marginX, 48, clientW - marginX * 2, 20, TRUE);
    MoveWindow(ctx->hChangelogLabel, marginX, 75, 100, 16, TRUE);
    MoveWindow(ctx->hChangelog, marginX, editY, clientW - marginX * 2, editH, TRUE);
    MoveWindow(ctx->hClose, clientW / 2 - btnW / 2, btnY, btnW, btnH, TRUE);

    // 将编辑框内部格式矩形对齐到 lineH 整数倍, 避免底部出现被裁剪的半行
    RECT fmt;
    SendMessageW(ctx->hChangelog, EM_GETRECT, 0, (LPARAM)&fmt);
    int fmtH = fmt.bottom - fmt.top;
    fmt.bottom = fmt.top + (fmtH / ctx->lineH) * ctx->lineH;
    SendMessageW(ctx->hChangelog, EM_SETRECT, 0, (LPARAM)&fmt);
    InvalidateRect(ctx->hChangelog, NULL, TRUE);
}

LRESULT CALLBACK AboutDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    AboutCtx* ctx = (AboutCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_GETMINMAXINFO) {
        MINMAXINFO* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = ABOUT_MIN_W;
        mmi->ptMinTrackSize.y = ABOUT_MIN_H;
        mmi->ptMaxTrackSize.x = ABOUT_MAX_W;
        mmi->ptMaxTrackSize.y = ABOUT_MAX_H;
        return 0;
    }
    if (msg == WM_SIZE && ctx) { LayoutAboutControls(ctx); return 0; }
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_DESTROY) {
        HWND hOwner = GetWindow(hDlg, GW_OWNER);
        if (hOwner && IsWindow(hOwner))
            PostMessage(hOwner, WM_APP_BRING_TO_TOP, 0, 0);
        if (ctx) {
            if (ctx->hGuiFont)   DeleteObject(ctx->hGuiFont);
            if (ctx->hTitleFont) DeleteObject(ctx->hTitleFont);
            delete ctx;
            SetWindowLongPtrW(hDlg, GWLP_USERDATA, 0);
        }
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) { DestroyWindow(hDlg); return 0; }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

}  // namespace

void ShowAboutDialog(HINSTANCE hInst, HWND owner, const wchar_t* version,
                     const wchar_t* changelog) {
    const wchar_t ABOUT_CLASS[] = L"AboutWindow";

    AboutCtx* ctx = new AboutCtx{};

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = ABOUT_CLASS;
    spec.title = L"关于 MusicPlayer";
    spec.proc = AboutDlgProc;
    spec.width = ABOUT_MIN_W;
    spec.height = ABOUT_MIN_H;
    spec.style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX;
    spec.icon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    spec.context = ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) { delete ctx; return; }
    ctx->hDlg = hDlg;

    ctx->hGuiFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    ctx->hTitleFont = CreateFontW(-18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");

    HDC hdc = GetDC(hDlg);
    HFONT hOldFont = (HFONT)SelectObject(hdc, ctx->hGuiFont);
    TEXTMETRICW tm;
    GetTextMetricsW(hdc, &tm);
    SelectObject(hdc, hOldFont);
    ReleaseDC(hDlg, hdc);
    ctx->lineH = tm.tmHeight;

    ctx->hTitle = CreateWindowExW(0, L"STATIC", L"MusicPlayer",
        WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hDlg, NULL, hInst, NULL);
    SendMessageW(ctx->hTitle, WM_SETFONT, (WPARAM)ctx->hTitleFont, TRUE);

    wchar_t verBuf[64];
    swprintf(verBuf, 64, L"版本: %ls", version);
    ctx->hVersion = CreateWindowExW(0, L"STATIC", verBuf,
        WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hDlg, NULL, hInst, NULL);
    SendMessageW(ctx->hVersion, WM_SETFONT, (WPARAM)ctx->hGuiFont, TRUE);

    ctx->hChangelogLabel = CreateWindowExW(0, L"STATIC", L"更新历史:",
        WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hDlg, NULL, hInst, NULL);
    SendMessageW(ctx->hChangelogLabel, WM_SETFONT, (WPARAM)ctx->hGuiFont, TRUE);

    ctx->hChangelog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", changelog,
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
        ES_AUTOVSCROLL | WS_VSCROLL | ES_LEFT,
        0, 0, 0, 0, hDlg, NULL, hInst, NULL);
    SendMessageW(ctx->hChangelog, WM_SETFONT, (WPARAM)ctx->hGuiFont, TRUE);
    SendMessageW(ctx->hChangelog, EM_SETSEL, 0, 0);

    ctx->hClose = CreateWindowExW(0, L"BUTTON", L"确定",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        0, 0, 0, 0, hDlg, (HMENU)IDOK, hInst, NULL);
    SendMessageW(ctx->hClose, WM_SETFONT, (WPARAM)ctx->hGuiFont, TRUE);

    LayoutAboutControls(ctx);
    ShowWindow(hDlg, SW_SHOW);
}
