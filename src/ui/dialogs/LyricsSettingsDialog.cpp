// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "UiDpi.h"
#include "Dialogs.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "Settings.h"

#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <string>

namespace {

constexpr int IDC_LYRICS_FIRST_COLOR = 501;
constexpr int IDC_LYRICS_FIRST_SIZE  = 502;
constexpr int IDC_LYRICS_NEXT_COLOR  = 503;
constexpr int IDC_LYRICS_NEXT_SIZE   = 504;

struct LyricsResult {
    bool ok = false;
    LyricsStyle style{};
};

struct PreviewState {
    COLORREF firstColor = RGB(255, 255, 255);
    COLORREF secondColor = RGB(150, 150, 150);
    int firstSize = 30;
    int secondSize = 20;
};

void PaintPreview(HWND h, HDC dc, const PreviewState* st) {
    const auto& p = Theme::Current();
    RECT rc{};
    GetClientRect(h, &rc);
    int saved = SaveDC(dc);
    int savedGdi = SaveDC(dc);
    // 深色示例底板, 便于预览白色/浅色歌词
    DialogUi::FillBackground(dc, rc, RGB(34, 38, 48));
    HBRUSH br = CreateSolidBrush(p.border);
    FrameRect(dc, &rc, br);
    DeleteObject(br);
    if (!st) { RestoreDC(dc, savedGdi); RestoreDC(dc, saved); return; }

    auto px = UiDpi::For(h);
    int px1 = px(std::clamp(st->firstSize, 12, 40));
    int px2 = px(std::clamp(st->secondSize, 12, 32));
    int maxTotal = std::max(20, (int)(rc.bottom - rc.top) - 20);
    if (px1 + px2 + 12 > maxTotal) {
        double scale = (double)(maxTotal - 12) / (px1 + px2);
        px1 = std::max(10, (int)(px1 * scale));
        px2 = std::max(10, (int)(px2 * scale));
    }
    HFONT f1 = DialogUi::CreateFontPx(px1, true);
    HFONT f2 = DialogUi::CreateFontPx(px2, false);
    int totalH = px1 + 6 + px2;
    int y = rc.top + ((rc.bottom - rc.top) - totalH) / 2;
    RECT r1{rc.left + 16, y, rc.right - 16, y + px1 + 4};
    RECT r2{rc.left + 16, r1.bottom + 2, rc.right - 16, r1.bottom + 2 + px2 + 4};
    HGDIOBJ old = SelectObject(dc, f1);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, st->firstColor);
    DrawTextW(dc, L"示例歌词第一行 / First line", -1, &r1,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, f2);
    SetTextColor(dc, st->secondColor);
    DrawTextW(dc, L"第二行译文 / Second line preview", -1, &r2,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    DeleteObject(f1);
    DeleteObject(f2);
    RestoreDC(dc, savedGdi);
    RestoreDC(dc, saved);
}

LRESULT CALLBACK PreviewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        auto* cs = (CREATESTRUCTW*)lp;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        auto* st = (PreviewState*)GetWindowLongPtrW(h, GWLP_USERDATA);
        PaintPreview(h, dc, st);
        EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_PRINTCLIENT) {
        auto* st = (PreviewState*)GetWindowLongPtrW(h, GWLP_USERDATA);
        PaintPreview(h, (HDC)wp, st);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

struct LyricsCtx {
    std::function<void(HWND)> matching;
    HWND hDlg = nullptr;
    HFONT hFont = nullptr;
    HFONT hTitleFont = nullptr;
    HFONT hSectionFont = nullptr;
    HWND hFirstColor = nullptr, hFirstSize = nullptr;
    HWND hNextColor = nullptr, hNextSize = nullptr;
    HWND hFirstColorSwatch = nullptr, hNextColorSwatch = nullptr;
    HWND hFirstErr = nullptr, hNextErr = nullptr;
    HWND hPreview = nullptr;
    HWND hOk = nullptr, hCancel = nullptr;
    HFONT hErrFont = nullptr;
    PreviewState preview;
    bool firstColorValid = true, nextColorValid = true;
    bool firstSizeValid = true, nextSizeValid = true;
    bool running = false;
};

bool ParseSizeText(HWND hEdit, int& out) {
    wchar_t buf[32]{};
    GetWindowTextW(hEdit, buf, 32);
    wchar_t* end = nullptr;
    long v = wcstol(buf, &end, 10);
    if (end == buf) return false;
    while (*end == L' ' || *end == L'\t') ++end;
    if (*end != L'\0') return false;
    if (v < 12 || v > 72) return false;
    out = (int)v;
    return true;
}

void UpdatePreviewFromDraft(LyricsCtx* ctx) {
    wchar_t buf[64]{};
    COLORREF c;
    if (ctx->firstColorValid && ParseColor((GetWindowTextW(ctx->hFirstColor, buf, 64), buf), c))
        ctx->preview.firstColor = c;
    if (ctx->nextColorValid && ParseColor((GetWindowTextW(ctx->hNextColor, buf, 64), buf), c))
        ctx->preview.secondColor = c;
    int v = 0;
    if (ctx->firstSizeValid && ParseSizeText(ctx->hFirstSize, v)) ctx->preview.firstSize = v;
    if (ctx->nextSizeValid && ParseSizeText(ctx->hNextSize, v)) ctx->preview.secondSize = v;
    if (ctx->hPreview) InvalidateRect(ctx->hPreview, nullptr, FALSE);
}

void ValidateAll(LyricsCtx* ctx, bool fromColor, bool fromSize) {
    wchar_t buf[64]{};
    const auto& p = Theme::Current();
    COLORREF c;
    GetWindowTextW(ctx->hFirstColor, buf, 64);
    ctx->firstColorValid = ParseColor(buf, c);
    if (ctx->firstColorValid) {
        DialogUi::SetSwatchColor(ctx->hFirstColorSwatch, c);
        SetWindowTextW(ctx->hFirstErr, L"支持 #RRGGBB 或 R,G,B");
        DialogUi::SetTextRole(ctx->hFirstErr, DialogUi::RoleSecondary);
    } else {
        SetWindowTextW(ctx->hFirstErr, L"格式无效，请输入 #RRGGBB 或 R,G,B");
        DialogUi::SetTextRole(ctx->hFirstErr, DialogUi::RoleDanger);
    }
    GetWindowTextW(ctx->hNextColor, buf, 64);
    ctx->nextColorValid = ParseColor(buf, c);
    if (ctx->nextColorValid) {
        DialogUi::SetSwatchColor(ctx->hNextColorSwatch, c);
        SetWindowTextW(ctx->hNextErr, L"支持 #RRGGBB 或 R,G,B");
        DialogUi::SetTextRole(ctx->hNextErr, DialogUi::RoleSecondary);
    } else {
        SetWindowTextW(ctx->hNextErr, L"格式无效，请输入 #RRGGBB 或 R,G,B");
        DialogUi::SetTextRole(ctx->hNextErr, DialogUi::RoleDanger);
    }
    int v = 0;
    ctx->firstSizeValid = ParseSizeText(ctx->hFirstSize, v);
    if (!ctx->firstSizeValid) {
        SetWindowTextW(ctx->hFirstErr, L"字号需在 12 ~ 72 之间");
        DialogUi::SetTextRole(ctx->hFirstErr, DialogUi::RoleDanger);
    }
    ctx->nextSizeValid = ParseSizeText(ctx->hNextSize, v);
    if (!ctx->nextSizeValid) {
        SetWindowTextW(ctx->hNextErr, L"字号需在 12 ~ 72 之间");
        DialogUi::SetTextRole(ctx->hNextErr, DialogUi::RoleDanger);
    }
    (void)fromColor; (void)fromSize; (void)p;
    InvalidateRect(ctx->hFirstErr, nullptr, TRUE);
    InvalidateRect(ctx->hNextErr, nullptr, TRUE);
    UpdatePreviewFromDraft(ctx);
}

void LayoutLabels(LyricsCtx* ctx) { (void)ctx; }

LRESULT CALLBACK LyricsSettingsDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = (LyricsCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) {
        DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        const auto& p = Theme::Current();
        RECT rc{};
        GetClientRect(hDlg, &rc);
        // 两条分隔线
        const auto px = UiDpi::For(hDlg);
        HBRUSH br = CreateSolidBrush(p.divider);
        int sy = DialogUi::DialogScrollY(hDlg);
        RECT l1{px(24), px(104) - sy, rc.right - px(24), px(105) - sy};
        RECT l2{px(24), px(224) - sy, rc.right - px(24), px(225) - sy};
        RECT l3{px(24), px(344) - sy, rc.right - px(24), px(345) - sy};
        FillRect(dc, &l1, br);
        FillRect(dc, &l2, br);
        FillRect(dc, &l3, br);
        DeleteObject(br);
        EndPaint(hDlg, &ps);
        return 0;
    }
    if (msg == Theme::kMsgThemeChanged) {
        if (ctx && ctx->hPreview) InvalidateRect(ctx->hPreview, nullptr, FALSE);
        RedrawWindow(hDlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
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
    if (msg == WM_VSCROLL) {
        DialogUi::HandleDialogScroll(hDlg, msg, wp, lp);
        return 0;
    }
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_NCDESTROY) {
        DialogUi::DestroyFont(ctx->hFont);
        DialogUi::DestroyFont(ctx->hTitleFont);
        DialogUi::DestroyFont(ctx->hSectionFont);
        DialogUi::DestroyFont(ctx->hErrFont);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == 505) { ctx->matching(hDlg); return 0; }
        int code = HIWORD(wp);
        if (id == IDOK) {
            ValidateAll(ctx, true, true);
            if (!ctx->firstColorValid) { SetFocus(ctx->hFirstColor); return 0; }
            if (!ctx->firstSizeValid) { SetFocus(ctx->hFirstSize); return 0; }
            if (!ctx->nextColorValid) { SetFocus(ctx->hNextColor); return 0; }
            if (!ctx->nextSizeValid) { SetFocus(ctx->hNextSize); return 0; }
            wchar_t buf[64]{};
            COLORREF c;
            GetWindowTextW(ctx->hFirstColor, buf, 64); ParseColor(buf, c);
            ctx->preview.firstColor = c;
            GetWindowTextW(ctx->hNextColor, buf, 64); ParseColor(buf, c);
            ctx->preview.secondColor = c;
            int v = 0;
            ParseSizeText(ctx->hFirstSize, v); ctx->preview.firstSize = v;
            ParseSizeText(ctx->hNextSize, v); ctx->preview.secondSize = v;
            auto* result = (LyricsResult*)GetPropW(hDlg, L"MPLyricsResult");
            if (result) {
                result->style.firstColor = ctx->preview.firstColor;
                result->style.secondColor = ctx->preview.secondColor;
                result->style.firstFontSize = ctx->preview.firstSize;
                result->style.secondFontSize = ctx->preview.secondSize;
                result->ok = true;
            }
            DestroyWindow(hDlg);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
        if (code == EN_CHANGE &&
            (id == IDC_LYRICS_FIRST_COLOR || id == IDC_LYRICS_NEXT_COLOR ||
             id == IDC_LYRICS_FIRST_SIZE || id == IDC_LYRICS_NEXT_SIZE)) {
            ValidateAll(ctx, false, false);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

void AddLabel(LyricsCtx* ctx, HWND dlg, HINSTANCE hi, const wchar_t* text, HFONT font,
              int x, int y, int w, int h, int role, int id = 0) {
    HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                             x, y, w, h, dlg, (HMENU)(INT_PTR)id, hi, nullptr);
    if (font) SendMessageW(s, WM_SETFONT, (WPARAM)font, TRUE);
    DialogUi::SetTextRole(s, role);
    (void)ctx;
}

HWND AddEdit(LyricsCtx* ctx, HWND dlg, HINSTANCE hi, const wchar_t* text, int id,
             int x, int y, int w, int h) {
    HWND e = CreateWindowExW(0, L"EDIT", text, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER | ES_AUTOHSCROLL,
                             x, y, w, h, dlg, (HMENU)(INT_PTR)id, hi, nullptr);
    if (ctx->hFont) SendMessageW(e, WM_SETFONT, (WPARAM)ctx->hFont, TRUE);
    SendMessageW(e, EM_SETLIMITTEXT, 32, 0);
    DialogUi::AttachEdit(e);
    return e;
}

}  // namespace

bool ShowLyricsSettingsDialog(HINSTANCE hInst, HWND owner, LyricsStyle& style, std::function<void(HWND)> matching) {
    const wchar_t DLG_CLASS[] = L"LyricsSettingsDlg";
    constexpr int clientW = 560, clientH = 516;

    LyricsResult result{false, style};
    LyricsCtx ctx;
    ctx.matching = matching;
    ctx.hFont = DialogUi::CreateFontPx(14);
    ctx.hTitleFont = DialogUi::CreateFontPx(20, true);
    ctx.hSectionFont = DialogUi::CreateFontPx(14, true);
    ctx.hErrFont = DialogUi::CreateFontPx(12);
    ctx.preview.firstColor = style.firstColor;
    ctx.preview.secondColor = style.secondColor;
    ctx.preview.firstSize = style.firstFontSize;
    ctx.preview.secondSize = style.secondFontSize;

    static bool previewClassRegistered = false;
    if (!previewClassRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = PreviewProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = L"MPLyricPreview";
        RegisterClassExW(&wc);
        previewClassRegistered = true;
    }

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = L"歌词设置";
    spec.proc = LyricsSettingsDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = &ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(ctx.hFont);
        DialogUi::DestroyFont(ctx.hTitleFont);
        DialogUi::DestroyFont(ctx.hSectionFont);
        DialogUi::DestroyFont(ctx.hErrFont);
        return false;
    }
    ctx.hDlg = hDlg;
    SetPropW(hDlg, L"MPLyricsResult", &result);

    AddLabel(&ctx, hDlg, hInst, L"歌词设置", ctx.hTitleFont, 24, 16, 400, 30, DialogUi::RolePrimary);
    AddLabel(&ctx, hDlg, hInst, L"调整桌面歌词首行与次行的颜色和字号", ctx.hFont, 24, 50, 480, 22,
             DialogUi::RoleSecondary);

    AddLabel(&ctx, hDlg, hInst, L"首行歌词", ctx.hSectionFont, 24, 78, 200, 24, DialogUi::RolePrimary);

    AddLabel(&ctx, hDlg, hInst, L"颜色", ctx.hFont, 24, 114, 64, 28, DialogUi::RolePrimary);
    ctx.hFirstColor = AddEdit(&ctx, hDlg, hInst, ColorToHex(style.firstColor).c_str(),
                              IDC_LYRICS_FIRST_COLOR, 92, 112, 160, 30);
    ctx.hFirstColorSwatch = DialogUi::CreateSwatch(hDlg, 262, 113, 36, 28);
    DialogUi::SetSwatchColor(ctx.hFirstColorSwatch, style.firstColor);
    ctx.hFirstErr = CreateWindowExW(0, L"STATIC", L"支持 #RRGGBB 或 R,G,B",
                                    WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 312, 116, 230, 22,
                                    hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx.hFirstErr, WM_SETFONT, (WPARAM)ctx.hErrFont, TRUE);
    DialogUi::SetTextRole(ctx.hFirstErr, DialogUi::RoleSecondary);

    AddLabel(&ctx, hDlg, hInst, L"字号 (12 ~ 72)", ctx.hFont, 24, 154, 160, 28, DialogUi::RolePrimary);
    wchar_t szBuf[16];
    swprintf(szBuf, 16, L"%d", style.firstFontSize);
    ctx.hFirstSize = AddEdit(&ctx, hDlg, hInst, szBuf, IDC_LYRICS_FIRST_SIZE,
                             190, 152, 80, 30);

    AddLabel(&ctx, hDlg, hInst, L"次行歌词", ctx.hSectionFont, 24, 198, 200, 24, DialogUi::RolePrimary);

    AddLabel(&ctx, hDlg, hInst, L"颜色", ctx.hFont, 24, 234, 64, 28, DialogUi::RolePrimary);
    ctx.hNextColor = AddEdit(&ctx, hDlg, hInst, ColorToHex(style.secondColor).c_str(),
                             IDC_LYRICS_NEXT_COLOR, 92, 232, 160, 30);
    ctx.hNextColorSwatch = DialogUi::CreateSwatch(hDlg, 262, 233, 36, 28);
    DialogUi::SetSwatchColor(ctx.hNextColorSwatch, style.secondColor);
    ctx.hNextErr = CreateWindowExW(0, L"STATIC", L"支持 #RRGGBB 或 R,G,B",
                                   WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 312, 236, 230, 22,
                                   hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx.hNextErr, WM_SETFONT, (WPARAM)ctx.hErrFont, TRUE);
    DialogUi::SetTextRole(ctx.hNextErr, DialogUi::RoleSecondary);

    AddLabel(&ctx, hDlg, hInst, L"字号 (12 ~ 72)", ctx.hFont, 24, 274, 160, 28, DialogUi::RolePrimary);
    swprintf(szBuf, 16, L"%d", style.secondFontSize);
    ctx.hNextSize = AddEdit(&ctx, hDlg, hInst, szBuf, IDC_LYRICS_NEXT_SIZE,
                            190, 272, 80, 30);

    AddLabel(&ctx, hDlg, hInst, L"示例", ctx.hSectionFont, 24, 318, 200, 24, DialogUi::RolePrimary);
    ctx.hPreview = CreateWindowExW(0, L"MPLyricPreview", nullptr,
                                   WS_CHILD | WS_VISIBLE, 24, 354, clientW - 48, 86,
                                   hDlg, nullptr, hInst, &ctx.preview);

    DialogUi::CreateButton(hDlg, hInst, L"本地歌词匹配…", 505, 24, 458, 160, 34,
                           DialogUi::KindPush, ctx.hFont);
    ctx.hOk = DialogUi::CreateButton(hDlg, hInst, L"确定", IDOK, clientW - 24 - 96 - 12 - 96,
                                     458, 96, 34, DialogUi::KindPush, ctx.hFont,
                                     DialogUi::kFlagPrimary);
    ctx.hCancel = DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL,
                                         clientW - 24 - 96, 458, 96, 34,
                                         DialogUi::KindPush, ctx.hFont);

    SetFocus(ctx.hFirstColor);
    ValidateAll(&ctx, false, false);
    InitDialogDpi(hDlg, false, clientH);
    RunModalDialog(hDlg, owner);
    UnregisterDialogClass(hInst, DLG_CLASS);
    if (result.ok) style = result.style;
    return result.ok;
}
