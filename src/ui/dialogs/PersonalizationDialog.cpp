// SPDX-License-Identifier: GPL-3.0-only
#include "UiDpi.h"
#include "Dialogs.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "PathUtil.h"
#include "Settings.h"
#include "Wallpaper.h"
#include "WallpaperCrop.h"
#include "WallpaperAdjustDialog.h"
#include "TextFile.h"

#include <commdlg.h>
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <gdiplus.h>

namespace {

constexpr int IDC_MODE_LIGHT          = 700;
constexpr int IDC_MODE_DARK           = 701;
constexpr int IDC_MODE_SYSTEM         = 702;
constexpr int IDC_PRESET_BASE         = 710;
constexpr int IDC_CUSTOM_COLOR        = 714;
constexpr int IDC_WP_CHOOSE           = 720;
constexpr int IDC_WP_REMOVE           = 721;
constexpr int IDC_WP_ENABLE           = 722;
constexpr int IDC_WP_VISIBLE          = 723;
constexpr int IDC_WP_BLUR             = 724;
constexpr int IDC_WP_BAR              = 725;
constexpr int IDC_WP_ADJUST           = 726;
constexpr int IDC_RESTORE_DEFAULTS    = 730;
constexpr int IDC_EFFECT_BASE = 750, IDC_REGION_BASE = 760;
constexpr int IDC_FOREGROUND_BASE     = 740;
constexpr int IDC_APPLY               = 731;

namespace GP = Gdiplus;

void RgbToHsv(COLORREF c, double& h, double& s, double& v) {
    double r = GetRValue(c) / 255.0, g = GetGValue(c) / 255.0, b = GetBValue(c) / 255.0;
    double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    double d = mx - mn;
    v = mx;
    s = mx <= 1e-9 ? 0.0 : d / mx;
    if (d <= 1e-9) { h = 0.0; return; }
    if (mx == r) h = 60.0 * std::fmod((g - b) / d, 6.0);
    else if (mx == g) h = 60.0 * ((b - r) / d + 2.0);
    else h = 60.0 * ((r - g) / d + 4.0);
    if (h < 0) h += 360.0;
}

COLORREF HsvToRgb(double h, double s, double v) {
    h = std::fmod(h, 360.0);
    if (h < 0) h += 360.0;
    s = std::clamp(s, 0.0, 1.0);
    v = std::clamp(v, 0.0, 1.0);
    double c = v * s;
    double x = c * (1.0 - std::fabs(std::fmod(h / 60.0, 2.0) - 1.0));
    double m = v - c;
    double r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    auto to255 = [&](double u) { return (int)std::clamp(std::lround((u + m) * 255.0), 0L, 255L); };
    return RGB(to255(r), to255(g), to255(b));
}

GP::Color GpColor(COLORREF c, BYTE a = 255) {
    return GP::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

// ============ 自绘颜色选择器 ============

constexpr wchar_t kPickerClass[] = L"MPColorPickerDlg";
constexpr UINT kColorPicked = WM_APP + 451;

// Restore the immediate owner before destroying its active popup. In particular,
// dismissing the picker must leave the player disabled until Personalize closes.
void CloseAppearanceWindow(HWND dialog) {
    HWND owner = GetWindow(dialog, GW_OWNER);
    if (owner && GetActiveWindow() == dialog) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
    }
    CloseModalDialog(dialog);
}

struct ColorPickerCtx {
    HWND hDlg = nullptr;
    HFONT font = nullptr, smallFont = nullptr, titleFont = nullptr;
    double h = 0, s = 0, v = 1;
    COLORREF color = RGB(7, 90, 255);
    RECT svRect{}, hueRect{};
    void UpdateGeometry() {
        const auto px = UiDpi::For(hDlg);
        svRect = px.rect({24, 20, 284, 280});
        hueRect = px.rect({24, 296, 284, 314});
    }
    void InvalidatePicker(bool hue) const {
        RECT area = svRect;
        if (hue) area.bottom = hueRect.bottom;
        InflateRect(&area, 9, 9);
        InvalidateRect(hDlg, &area, FALSE);
    }
    bool dragSv = false, dragHue = false;
    bool updating = false;
    HWND hPreview = nullptr;
    HWND hHexEdit = nullptr;
    HWND hErr = nullptr;
    HWND hRgbLabel = nullptr;
    HWND hOk = nullptr, hCancel = nullptr;
    bool foreground = false;
};

void CpHsvToColor(ColorPickerCtx* c) {
    c->color = HsvToRgb(c->h, c->s, c->v);
}

void CpUpdateUI(ColorPickerCtx* c, bool updateHex) {
    if (!c) return;
    if (c->hPreview) DialogUi::SetSwatchColor(c->hPreview, c->color);
    if (c->hRgbLabel) {
        wchar_t buf[64];
        swprintf(buf, 64, L"RGB(%d, %d, %d)", (int)GetRValue(c->color),
                 (int)GetGValue(c->color), (int)GetBValue(c->color));
        SetWindowTextW(c->hRgbLabel, buf);
    }
    if (updateHex && c->hHexEdit) {
        c->updating = true;
        SetWindowTextW(c->hHexEdit, ColorToHex(c->color).c_str());
        c->updating = false;
    }
    if (c->hErr) SetWindowTextW(c->hErr, L"");
}

void CpPaint(ColorPickerCtx* c, HDC dc) {
    const auto& p = Theme::Current();
    RECT cr{};
    GetClientRect(c->hDlg, &cr);
    DialogUi::FillBackground(dc, cr, p.surface);
    if (!Theme::EnsureGdiplus()) return;
    GP::Graphics g(dc);
    g.SetSmoothingMode(GP::SmoothingModeNone);
    g.SetPixelOffsetMode(GP::PixelOffsetModeHalf);

    float sx = (float)c->svRect.left, sy = (float)c->svRect.top;
    float sw = (float)(c->svRect.right - c->svRect.left);
    float sh = (float)(c->svRect.bottom - c->svRect.top);
    // SV 方块: 纯色相底色 + 白/黑渐变
    {
        GP::SolidBrush base(GpColor(HsvToRgb(c->h, 1.0, 1.0)));
        g.FillRectangle(&base, sx, sy, sw, sh);
        GP::LinearGradientBrush white(GP::PointF(sx, sy), GP::PointF(sx + sw, sy),
                                      GP::Color(255, 255, 255, 255), GP::Color(0, 255, 255, 255));
        g.FillRectangle(&white, sx, sy, sw, sh);
        GP::LinearGradientBrush black(GP::PointF(sx, sy), GP::PointF(sx, sy + sh),
                                      GP::Color(0, 0, 0, 0), GP::Color(255, 0, 0, 0));
        g.FillRectangle(&black, sx, sy, sw, sh);
        GP::Pen border(GpColor(p.inputBorder), 1.0f);
        g.DrawRectangle(&border, sx, sy, sw, sh);
        float mx = sx + (float)c->s * (sw - 1.0f);
        float my = sy + (1.0f - (float)c->v) * (sh - 1.0f);
        GP::Pen outer(GpColor(RGB(0, 0, 0), 180), 1.0f);
        GP::Pen inner(GpColor(RGB(255, 255, 255)), 1.0f);
        g.DrawEllipse(&outer, mx - 7.0f, my - 7.0f, 14.0f, 14.0f);
        g.DrawEllipse(&inner, mx - 5.5f, my - 5.5f, 11.0f, 11.0f);
    }
    // 色相条
    float hx = (float)c->hueRect.left, hy = (float)c->hueRect.top;
    float hw = (float)(c->hueRect.right - c->hueRect.left);
    float hh = (float)(c->hueRect.bottom - c->hueRect.top);
    {
        GP::LinearGradientBrush hue(GP::PointF(hx, hy), GP::PointF(hx + hw, hy),
                                    GP::Color(255, 255, 0, 0), GP::Color(255, 255, 0, 0));
        GP::Color colors[7] = {
            GP::Color(255, 255, 0, 0), GP::Color(255, 255, 255, 0), GP::Color(255, 0, 255, 0),
            GP::Color(255, 0, 255, 255), GP::Color(255, 0, 0, 255), GP::Color(255, 255, 0, 255),
            GP::Color(255, 255, 0, 0)
        };
        GP::REAL pos[7] = {0.0f, 1.0f / 6, 2.0f / 6, 3.0f / 6, 4.0f / 6, 5.0f / 6, 1.0f};
        hue.SetInterpolationColors(colors, pos, 7);
        g.FillRectangle(&hue, hx, hy, hw, hh);
        GP::Pen border(GpColor(p.inputBorder), 1.0f);
        g.DrawRectangle(&border, hx, hy, hw, hh);
        float px = hx + (float)(c->h / 360.0) * (hw - 1.0f);
        RECT mr{(LONG)px - 2, c->hueRect.top - 3, (LONG)px + 3, c->hueRect.bottom + 3};
        DialogUi::FillBackground(dc, mr, RGB(255, 255, 255));
        RECT mr2{(LONG)px - 1, c->hueRect.top - 2, (LONG)px + 2, c->hueRect.bottom + 2};
        DialogUi::FillBackground(dc, mr2, RGB(0, 0, 0));
    }
}

void CpPickSv(ColorPickerCtx* c, POINT pt) {
    int w = std::max(1, (int)(c->svRect.right - c->svRect.left));
    int h = std::max(1, (int)(c->svRect.bottom - c->svRect.top));
    c->s = std::clamp((double)(pt.x - c->svRect.left) / (w - 1), 0.0, 1.0);
    c->v = std::clamp(1.0 - (double)(pt.y - c->svRect.top) / (h - 1), 0.0, 1.0);
    CpHsvToColor(c);
    CpUpdateUI(c, true);
    c->InvalidatePicker(false);
}

void CpPickHue(ColorPickerCtx* c, POINT pt) {
    int w = std::max(1, (int)(c->hueRect.right - c->hueRect.left));
    c->h = std::clamp((double)(pt.x - c->hueRect.left) / (w - 1), 0.0, 1.0) * 360.0;
    CpHsvToColor(c);
    CpUpdateUI(c, true);
    c->InvalidatePicker(true);
}

LRESULT CALLBACK ColorPickerProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* c = (ColorPickerCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        if (c && !IsRectEmpty(&ps.rcPaint)) {
            // Compose the base hue, both gradients and the cursor before presenting.
            RECT client{};
            GetClientRect(hDlg, &client);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP image = mem ? CreateCompatibleBitmap(dc, client.right, client.bottom) : nullptr;
            HGDIOBJ old = image ? SelectObject(mem, image) : nullptr;
            if (old) {
                const RECT& r = ps.rcPaint;
                IntersectClipRect(mem, r.left, r.top, r.right, r.bottom);
                CpPaint(c, mem);
                BitBlt(dc, r.left, r.top, r.right-r.left, r.bottom-r.top, mem, r.left, r.top, SRCCOPY);
                SelectObject(mem, old);
            } else {
                CpPaint(c, dc);
            }
            if (image) DeleteObject(image);
            if (mem) DeleteDC(mem);
        }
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
    if (!c) return DefWindowProcW(hDlg, msg, wp, lp);
    if (msg == WM_SIZE) c->UpdateGeometry();
    if (msg == WM_CLOSE) { CloseAppearanceWindow(hDlg); return 0; }
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, 0);
        c->hDlg = nullptr;
        DialogUi::DestroyFont(c->font);
        DialogUi::DestroyFont(c->smallFont);
        DialogUi::DestroyFont(c->titleFont);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_LBUTTONDOWN) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (PtInRect(&c->svRect, pt)) {
            c->dragSv = true;
            SetCapture(hDlg);
            CpPickSv(c, pt);
            return 0;
        }
        if (PtInRect(&c->hueRect, pt)) {
            c->dragHue = true;
            SetCapture(hDlg);
            CpPickHue(c, pt);
            return 0;
        }
    }
    if (msg == WM_MOUSEMOVE && (c->dragSv || c->dragHue)) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (c->dragSv) CpPickSv(c, pt);
        if (c->dragHue) CpPickHue(c, pt);
        return 0;
    }
    if (msg == WM_LBUTTONUP && (c->dragSv || c->dragHue)) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (c->dragSv) CpPickSv(c, pt);
        else CpPickHue(c, pt);
        c->dragSv = c->dragHue = false;
        if (GetCapture() == hDlg) ReleaseCapture();
        return 0;
    }
    if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
        c->dragSv = c->dragHue = false;
        if (msg == WM_CANCELMODE && GetCapture() == hDlg) ReleaseCapture();
        return 0;
    }
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hDlg, &pt);
        if (PtInRect(&c->svRect, pt) || PtInRect(&c->hueRect, pt)) {
            SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32515)));
            return TRUE;
        }
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) {
            // 校验当前十六进制输入
            wchar_t buf[64]{};
            GetWindowTextW(c->hHexEdit, buf, 64);
            COLORREF parsed;
            if (!ParseColor(buf, parsed)) {
                SetWindowTextW(c->hErr, L"请输入有效的 #RRGGBB 或 R,G,B");
                DialogUi::SetTextRole(c->hErr, DialogUi::RoleDanger);
                SetFocus(c->hHexEdit);
                return 0;
            }
            HWND owner = GetWindow(hDlg, GW_OWNER);
            const bool foreground = c->foreground;
            CloseAppearanceWindow(hDlg);
            if (IsWindow(owner)) SendMessageW(owner, kColorPicked, foreground, parsed);
            return 0;
        }
        if (id == IDCANCEL) { CloseAppearanceWindow(hDlg); return 0; }
        if (id == 800 && HIWORD(wp) == EN_CHANGE) {
            if (c->updating) return 0;
            wchar_t buf[64]{};
            GetWindowTextW(c->hHexEdit, buf, 64);
            COLORREF parsed;
            if (ParseColor(buf, parsed)) {
                c->color = parsed;
                RgbToHsv(c->color, c->h, c->s, c->v);
                CpUpdateUI(c, false);
                c->InvalidatePicker(true);
            } else {
                SetWindowTextW(c->hErr, L"格式: #RRGGBB 或 R,G,B");
                DialogUi::SetTextRole(c->hErr, DialogUi::RoleDanger);
                InvalidateRect(c->hErr, nullptr, TRUE);
            }
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

void ShowColorPickerDialog(ColorPickerCtx& c, HINSTANCE hInst, HWND owner,
                           COLORREF initial, bool foreground) {
    if (c.hDlg) return;
    constexpr int clientW = 520, clientH = 430;
    c = ColorPickerCtx{};
    c.foreground = foreground;
    c.color = initial;
    RgbToHsv(initial, c.h, c.s, c.v);
    c.font = DialogUi::CreateFontPx(14);
    c.smallFont = DialogUi::CreateFontPx(12);
    c.titleFont = DialogUi::CreateFontPx(18, true);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = kPickerClass;
    spec.title = foreground ? L"自定义壁纸前景色" : L"自定义强调色";
    spec.proc = ColorPickerProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_CLIPCHILDREN;
    spec.context = &c;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(c.font);
        DialogUi::DestroyFont(c.smallFont);
        DialogUi::DestroyFont(c.titleFont);
        return;
    }
    c.hDlg = hDlg;
    c.UpdateGeometry();

    auto label = [&](const wchar_t* text, HFONT f, int x, int y, int w, int h, int role) {
        HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                 x, y, w, h, hDlg, nullptr, hInst, nullptr);
        if (f) SendMessageW(s, WM_SETFONT, (WPARAM)f, TRUE);
        DialogUi::SetTextRole(s, role);
        return s;
    };
    label(L"饱和度 / 明度", c.smallFont, 24, 4, 200, 16, DialogUi::RoleSecondary);
    label(L"色相", c.smallFont, 24, 324, 200, 16, DialogUi::RoleSecondary);

    c.hPreview = DialogUi::CreateSwatch(hDlg, 308, 20, 188, 72);
    label(L"颜色值 (#RRGGBB 或 R,G,B)", c.smallFont, 308, 104, 190, 18, DialogUi::RoleSecondary);
    c.hHexEdit = CreateWindowExW(0, L"EDIT", ColorToHex(initial).c_str(),
                                 WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER | ES_AUTOHSCROLL,
                                 308, 128, 188, 32, hDlg, (HMENU)800, hInst, nullptr);
    SendMessageW(c.hHexEdit, WM_SETFONT, (WPARAM)c.font, TRUE);
    SendMessageW(c.hHexEdit, EM_SETLIMITTEXT, 24, 0);
    DialogUi::AttachEdit(c.hHexEdit);
    c.hErr = label(L"", c.smallFont, 308, 164, 188, 18, DialogUi::RoleDanger);
    c.hRgbLabel = label(L"", c.smallFont, 308, 190, 188, 20, DialogUi::RoleSecondary);

    c.hOk = DialogUi::CreateButton(hDlg, hInst, L"确定", IDOK, clientW - 24 - 96 - 12 - 96, 376,
                                   96, 34, DialogUi::KindPush, c.font, DialogUi::kFlagPrimary);
    c.hCancel = DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL, clientW - 24 - 96, 376,
                                       96, 34, DialogUi::KindPush, c.font);
    CpUpdateUI(&c, true);

    InitDialogDpi(hDlg);
    // Use the existing personalization message loop, not a nested dispatch
    // inside the color button's WM_COMMAND.
    EnableWindow(owner, FALSE);
    ShowWindow(hDlg, SW_SHOW);
    SetFocus(c.hHexEdit);
}

// ============ 个性化设置窗口 ============

struct PersonalizeCtx {
    ColorPickerCtx picker;
    HWND hDlg = nullptr;
    HINSTANCE hInst = nullptr;
    HFONT font = nullptr, smallFont = nullptr, titleFont = nullptr, sectionFont = nullptr;
    Theme::Prefs applied;
    Theme::Prefs draft;
    std::wstring stagedPath;
    std::wstring stagedRelName;
    std::wstring stagedDisplayName;
    bool stagedCommitted = false;
    const PersonalizeCallbacks* callbacks = nullptr;
    bool updating = false;

    HWND hModeLight = nullptr, hModeDark = nullptr, hModeSys = nullptr;
    HWND hPresets[4]{};
    HWND hCustomBtn = nullptr;
    HWND hCustomValue = nullptr;
    HWND hWpStatus = nullptr;
    HWND hWpChoose = nullptr, hWpRemove = nullptr, hWpEnable = nullptr, hWpAdjust = nullptr;
    HWND hWpHint = nullptr;
    HWND hLblVisible = nullptr, hLblBlur = nullptr;
    HWND hFg[5]{}, hStyle[3]{}, hRegion[2]{};
    bool editBar = false;
    int& Visibility() { return editBar ? draft.barVisible : draft.wallpaperVisible; }
    int& Blur() { return editBar ? draft.barBlur : draft.wallpaperBlur; }
    HWND hVisibilityHint = nullptr;
    HWND hVisible = nullptr, hBlur = nullptr;
    HWND hValVisible = nullptr, hValBlur = nullptr;
    HWND hWpBar = nullptr;
    HWND hRestore = nullptr, hOk = nullptr, hCancel = nullptr, hApply = nullptr;
};

std::wstring DraftSourceOverride(const PersonalizeCtx* c) {
    if (c->draft.wallpaperFile.empty()) return L"";
    if (!c->stagedPath.empty() && c->draft.wallpaperFile == c->stagedRelName)
        return c->stagedPath;
    return L"";
}

void UpdateVisibilityHint(PersonalizeCtx* c) {
    if (!c->hVisibilityHint) return;
    SetWindowTextW(c->hVisibilityHint, c->Visibility() > 80
        ? L"遮罩减弱，文字或图标可能较难辨认" : L"100% 时移除遮罩，保留模糊效果");
}

void UpdateControls(PersonalizeCtx* c) {
    if (!c || !c->hDlg) return;
    c->updating = true;
    DialogUi::SelectRadio({c->hModeLight, c->hModeDark, c->hModeSys},
                          c->draft.mode == 1 ? c->hModeDark
                                             : (c->draft.mode == 2 ? c->hModeSys : c->hModeLight));
    for (int i = 0; i < 4; ++i) {
        if (c->hPresets[i]) {
            DialogUi::SetBadgeActive(c->hPresets[i], c->draft.accentPreset == i);
            DialogUi::SetButtonColor(c->hPresets[i], Theme::PresetColor(i));
        }
    }
    if (c->hCustomBtn) {
        DialogUi::SetBadgeActive(c->hCustomBtn, c->draft.accentPreset == 4);
        DialogUi::SetButtonColor(c->hCustomBtn, c->draft.accentCustom);
    }
    if (c->hCustomValue) {
        wchar_t buf[64];
        swprintf(buf, 64, L"自定义: %ls", ColorToHex(c->draft.accentCustom).c_str());
        SetWindowTextW(c->hCustomValue, buf);
    }

    bool hasImage = !c->draft.wallpaperFile.empty();
    if (!c->draft.wallpaperBar) c->editBar = false;
    UpdateVisibilityHint(c);
    for (int i = 0; i < 2; ++i) {
        DialogUi::SetChecked(c->hRegion[i], i == (int)c->editBar);
        EnableWindow(c->hRegion[i], hasImage && (!i || c->draft.wallpaperBar));
    }
    for (int i = 0; i < 3; ++i) {
        DialogUi::SetChecked(c->hStyle[i], c->draft.wallpaperTextStyle == i);
        EnableWindow(c->hStyle[i], hasImage);
    }
    for (int i = 1; i < 5; ++i) {
        if (!c->hFg[i]) continue;
        EnableWindow(c->hFg[i], hasImage);
        if (i == 3) {
            DialogUi::SetButtonColor(c->hFg[i], c->draft.wallpaperColor);
            DialogUi::SetBadgeActive(c->hFg[i], c->draft.wallpaperForeground == i);
        } else {
            DialogUi::SetChecked(c->hFg[i], c->draft.wallpaperForeground == i);
        }
    }
    if (c->hWpStatus) {
        std::wstring st = L"未设置壁纸";
        if (hasImage) {
            if (!c->stagedPath.empty() && c->draft.wallpaperFile == c->stagedRelName)
                st = L"待应用: " + c->stagedDisplayName;
            else
                st = L"已设置壁纸 (" + c->draft.wallpaperFile + L")";
        }
        SetWindowTextW(c->hWpStatus, st.c_str());
    }
    if (c->hWpChoose) EnableWindow(c->hWpChoose, TRUE);
    if (c->hWpRemove) EnableWindow(c->hWpRemove, hasImage);
    if (c->hWpAdjust) EnableWindow(c->hWpAdjust, hasImage);
    if (c->hWpHint) {
        bool showHint = hasImage && Theme::IsHighContrast();
        if (showHint) SetWindowTextW(c->hWpHint, L"当前高对比度模式下不显示壁纸");
        ShowWindow(c->hWpHint, showHint ? SW_SHOWNA : SW_HIDE);
    }
    if (c->hWpEnable) {
        DialogUi::SetChecked(c->hWpEnable, c->draft.wallpaperEnabled);
        EnableWindow(c->hWpEnable, hasImage);
    }
    if (c->hVisible) {
        SendMessageW(c->hVisible, TBM_SETPOS, FALSE, c->Visibility());
        EnableWindow(c->hVisible, hasImage);
        InvalidateRect(c->hVisible, nullptr, FALSE);
    }
    if (c->hBlur) {
        SendMessageW(c->hBlur, TBM_SETPOS, FALSE, c->Blur());
        EnableWindow(c->hBlur, hasImage);
        InvalidateRect(c->hBlur, nullptr, FALSE);
    }
    if (c->hValVisible) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", c->Visibility());
        SetWindowTextW(c->hValVisible, buf);
    }
    if (c->hValBlur) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", c->Blur());
        SetWindowTextW(c->hValBlur, buf);
    }
    if (c->hWpBar) {
        DialogUi::SetChecked(c->hWpBar, c->draft.wallpaperBar);
        EnableWindow(c->hWpBar, hasImage);
    }
    int labelRole = hasImage ? DialogUi::RolePrimary : DialogUi::RoleMuted;
    if (c->hLblVisible) { DialogUi::SetTextRole(c->hLblVisible, labelRole); InvalidateRect(c->hLblVisible, nullptr, TRUE); }
    if (c->hLblBlur) { DialogUi::SetTextRole(c->hLblBlur, labelRole); InvalidateRect(c->hLblBlur, nullptr, TRUE); }
    if (c->hValVisible) { DialogUi::SetTextRole(c->hValVisible, hasImage ? DialogUi::RolePrimary : DialogUi::RoleMuted); InvalidateRect(c->hValVisible, nullptr, TRUE); }
    if (c->hValBlur) { DialogUi::SetTextRole(c->hValBlur, hasImage ? DialogUi::RolePrimary : DialogUi::RoleMuted); InvalidateRect(c->hValBlur, nullptr, TRUE); }
    c->updating = false;
    RedrawWindow(c->hDlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void NotifyPreview(PersonalizeCtx* c) {
    if (!c || !c->callbacks || !c->callbacks->onPreview) return;
    c->callbacks->onPreview(c->draft, DraftSourceOverride(c));
}

bool ApplyDraft(PersonalizeCtx* c) {
    if (!c || !c->callbacks || !c->callbacks->onApply) return true;
    if (c->draft == c->applied && c->stagedPath.empty()) return true;
    const bool hadImport = !c->stagedPath.empty();
    PersonalizeApplyRequest req;
    req.relName = c->stagedRelName;
    if (c->draft.wallpaperFile.empty()) {
        req.relName.clear();
    } else if (!c->stagedPath.empty() && c->draft.wallpaperFile == c->stagedRelName) {
        req.stagedFile = c->stagedPath;
    } else {
        req.relName.clear();
    }
    if (!c->callbacks->onApply(c->draft, req)) {
        if (!req.stagedFile.empty() && req.stagedFile != c->stagedPath) {
            c->stagedPath = req.stagedFile;
            c->stagedCommitted = req.stagedCommitted;
        } else if (req.stagedCommitted) {
            c->stagedCommitted = true;
        }
        MessageBoxW(c->hDlg, req.error.empty() ? L"无法应用壁纸设置。" : req.error.c_str(),
                    L"应用失败", MB_OK | MB_ICONWARNING);
        UpdateControls(c);
        return false;
    }
    c->applied = c->draft;
    c->stagedPath.clear();
    c->stagedRelName.clear();
    c->stagedDisplayName.clear();
    c->stagedCommitted = false;
    if (hadImport) UpdateControls(c);
    return true;
}

void CancelAndClose(PersonalizeCtx* c, HWND hDlg) {
    if (c->callbacks && c->callbacks->onCancel) c->callbacks->onCancel();
    if (!c->stagedPath.empty()) {
        if (!c->stagedCommitted) Wallpaper::RemoveStaged(c->stagedPath);
        c->stagedPath.clear();
        c->stagedRelName.clear();
        c->stagedDisplayName.clear();
        c->stagedCommitted = false;
    }
    CloseAppearanceWindow(hDlg);
}

void ChooseWallpaper(PersonalizeCtx* c) {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = c->hDlg;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"图片文件 (*.jpg;*.jpeg;*.png;*.bmp)\0*.jpg;*.jpeg;*.png;*.bmp\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrTitle = L"选择壁纸图片";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    std::wstring source = file;
    std::wstring stagedPath, relName, error;
    if (!Wallpaper::StageImport(source, GetDataDirectory(), stagedPath, relName, error)) {
        MessageBoxW(c->hDlg, error.empty() ? L"无法导入所选图片。" : error.c_str(),
                    L"导入壁纸失败", MB_OK | MB_ICONWARNING);
        return;
    }
    if (!c->stagedPath.empty() && !c->stagedCommitted && c->stagedPath != stagedPath)
        Wallpaper::RemoveStaged(c->stagedPath);
    bool sameResource = (c->draft.wallpaperFile == relName);
    c->stagedPath = stagedPath;
    c->stagedRelName = relName;
    c->stagedDisplayName = PathUtil::DisplayName(source);
    c->stagedCommitted = false;
    bool firstImage = c->applied.wallpaperFile.empty();
    c->draft.wallpaperFile = relName;
    c->draft.wallpaperEnabled = true;
    if (!sameResource) {
        c->draft.wallpaperZoomPermille = WallpaperCrop::kDefaultZoomPermille;
        c->draft.wallpaperCenterXPpm = WallpaperCrop::kDefaultCenterPpm;
        c->draft.wallpaperCenterYPpm = WallpaperCrop::kDefaultCenterPpm;
    }
    if (firstImage) {
        c->editBar = false;
        c->draft.barVisible = 80;
        c->draft.barBlur = 0;
        c->Visibility() = 80;
        c->Blur() = 0;
        c->draft.wallpaperBar = false;
    }
    UpdateControls(c);
    NotifyPreview(c);
}

void RemoveWallpaper(PersonalizeCtx* c) {
    if (!c->stagedPath.empty()) {
        if (!c->stagedCommitted) Wallpaper::RemoveStaged(c->stagedPath);
        c->stagedPath.clear();
        c->stagedRelName.clear();
        c->stagedDisplayName.clear();
        c->stagedCommitted = false;
    }
    c->draft.wallpaperFile.clear();
    c->draft.wallpaperEnabled = false;
    c->draft.wallpaperZoomPermille = WallpaperCrop::kDefaultZoomPermille;
    c->draft.wallpaperCenterXPpm = WallpaperCrop::kDefaultCenterPpm;
    c->draft.wallpaperCenterYPpm = WallpaperCrop::kDefaultCenterPpm;
    UpdateControls(c);
    NotifyPreview(c);
}

void RestoreDefaults(PersonalizeCtx* c) {
    if (!c->stagedPath.empty()) {
        if (!c->stagedCommitted) Wallpaper::RemoveStaged(c->stagedPath);
        c->stagedPath.clear();
        c->stagedRelName.clear();
        c->stagedDisplayName.clear();
        c->stagedCommitted = false;
    }
    Theme::Prefs def;
    c->draft = def;
    UpdateControls(c);
    NotifyPreview(c);
}

void AdjustWallpaper(PersonalizeCtx* c) {
    if (!c || c->draft.wallpaperFile.empty()) return;
    std::wstring source;
    if (!c->stagedPath.empty() && c->draft.wallpaperFile == c->stagedRelName)
        source = c->stagedPath;
    else
        source = Wallpaper::ResourcePath(c->draft.wallpaperFile);
    if (source.empty() || GetFileAttributesW(source.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(c->hDlg, L"无法读取壁纸，请重新选择图片", L"调整壁纸",
                    MB_OK | MB_ICONWARNING);
        return;
    }
    WallpaperCrop::State state;
    WallpaperCrop::FromConfigInts(c->draft.wallpaperZoomPermille,
                                  c->draft.wallpaperCenterXPpm,
                                  c->draft.wallpaperCenterYPpm, state);
    std::function<bool(int&, int&, int&)> getTarget;
    if (c->callbacks) getTarget = c->callbacks->getTarget;
    if (ShowWallpaperAdjustDialog(c->hInst, c->hDlg, source, c->draft, getTarget, state)) {
        WallpaperCrop::ToConfigInts(state, c->draft.wallpaperZoomPermille,
                                    c->draft.wallpaperCenterXPpm,
                                    c->draft.wallpaperCenterYPpm);
        NotifyPreview(c);
    }
}

LRESULT CALLBACK PersonalizeDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* c = (PersonalizeCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) {
        if (c) DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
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
        int sy = DialogUi::DialogScrollY(hDlg);
        RECT lines[] = {
            {px(24), px(72) - sy, cr.right - px(24), px(73) - sy},
            {px(24), px(286) - sy, cr.right - px(24), px(287) - sy},
            {px(24), px(398) - sy, cr.right - px(24), px(399) - sy},
            {px(24), px(630) - sy, cr.right - px(24), px(631) - sy},
        };
        for (auto& r : lines) FillRect(dc, &r, br);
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
    if (!c) return DefWindowProcW(hDlg, msg, wp, lp);
    if (c->picker.hDlg && (msg == WM_COMMAND || msg == WM_CLOSE)) return 0;
    if (msg == kColorPicked) {
        if (wp) {
            c->draft.wallpaperForeground = 3;
            c->draft.wallpaperColor = static_cast<COLORREF>(lp);
        } else {
            c->draft.accentPreset = 4;
            c->draft.accentCustom = static_cast<COLORREF>(lp);
        }
        UpdateControls(c);
        NotifyPreview(c);
        return 0;
    }
    if (msg == WM_VSCROLL) {
        DialogUi::HandleDialogScroll(hDlg, msg, wp, lp);
        return 0;
    }
    if (msg == WM_HSCROLL) {
        if (c->updating) return 0;
        HWND ctrl = (HWND)lp;
        int pos = (int)SendMessageW(ctrl, TBM_GETPOS, 0, 0);
        if (ctrl == c->hVisible) {
            c->Visibility() = std::clamp(pos, 0, 100);
            UpdateVisibilityHint(c);
            if (c->hValVisible) {
                wchar_t buf[16]; swprintf(buf, 16, L"%d%%", c->Visibility());
                SetWindowTextW(c->hValVisible, buf);
            }
            NotifyPreview(c);
        } else if (ctrl == c->hBlur) {
            c->Blur() = std::clamp(pos, 0, 100);
            if (c->hValBlur) {
                wchar_t buf[16]; swprintf(buf, 16, L"%d%%", c->Blur());
                SetWindowTextW(c->hValBlur, buf);
            }
            NotifyPreview(c);
        }
        return 0;
    }
    if (msg == WM_CLOSE) { CancelAndClose(c, hDlg); return 0; }
    if (msg == WM_DESTROY) {
        if (!c->stagedPath.empty()) {
            if (!c->stagedCommitted) Wallpaper::RemoveStaged(c->stagedPath);
            c->stagedPath.clear();
            c->stagedCommitted = false;
        }
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, 0);
        c->hDlg = nullptr;
        DialogUi::DestroyFont(c->font);
        DialogUi::DestroyFont(c->smallFont);
        DialogUi::DestroyFont(c->titleFont);
        DialogUi::DestroyFont(c->sectionFont);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) {
            if (ApplyDraft(c)) CloseAppearanceWindow(hDlg);
            return 0;
        }
        if (id == IDCANCEL) { CancelAndClose(c, hDlg); return 0; }
        if (id == IDC_APPLY) { ApplyDraft(c); return 0; }
        if (id == IDC_RESTORE_DEFAULTS) { RestoreDefaults(c); return 0; }
        if (id == IDC_MODE_LIGHT || id == IDC_MODE_DARK || id == IDC_MODE_SYSTEM) {
            c->draft.mode = id == IDC_MODE_DARK ? 1 : (id == IDC_MODE_SYSTEM ? 2 : 0);
            UpdateControls(c);
            NotifyPreview(c);
            return 0;
        }
        if (id >= IDC_PRESET_BASE && id < IDC_PRESET_BASE + 4) {
            c->draft.accentPreset = id - IDC_PRESET_BASE;
            UpdateControls(c);
            NotifyPreview(c);
            return 0;
        }
        if (id == IDC_CUSTOM_COLOR) {
            COLORREF picked = c->draft.accentPreset == 4 ? c->draft.accentCustom
                                                          : Theme::PresetColor(c->draft.accentPreset);
            ShowColorPickerDialog(c->picker, c->hInst, hDlg, picked, false);
            return 0;
        }
        if (id == IDC_REGION_BASE || id == IDC_REGION_BASE + 1) {
            c->editBar = id == IDC_REGION_BASE + 1;
            UpdateControls(c);
            return 0;
        }
        if (id >= IDC_EFFECT_BASE && id < IDC_EFFECT_BASE + 3) {
            c->draft.wallpaperTextStyle = id - IDC_EFFECT_BASE;
            UpdateControls(c);
            NotifyPreview(c);
            return 0;
        }
        if (id > IDC_FOREGROUND_BASE && id < IDC_FOREGROUND_BASE + 5) {
            const int mode = id - IDC_FOREGROUND_BASE;
            if (mode == 3) {
                ShowColorPickerDialog(c->picker, c->hInst, hDlg, c->draft.wallpaperColor, true);
                return 0;
            }
            c->draft.wallpaperForeground = mode;
            UpdateControls(c);
            NotifyPreview(c);
            return 0;
        }
        if (id == IDC_WP_CHOOSE) { ChooseWallpaper(c); return 0; }
        if (id == IDC_WP_REMOVE) { RemoveWallpaper(c); return 0; }
        if (id == IDC_WP_ADJUST) { AdjustWallpaper(c); return 0; }
        if (id == IDC_WP_ENABLE) {
            c->draft.wallpaperEnabled = !c->draft.wallpaperEnabled;
            UpdateControls(c);
            NotifyPreview(c);
            return 0;
        }
        if (id == IDC_WP_BAR) {
            c->draft.wallpaperBar = !c->draft.wallpaperBar;
            UpdateControls(c);
            NotifyPreview(c);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

}  // namespace

void ShowPersonalizationDialog(HINSTANCE hInst, HWND owner, const Theme::Prefs& applied,
                               const PersonalizeCallbacks& callbacks) {
    const wchar_t DLG_CLASS[] = L"PersonalizeDlg";
    constexpr int clientW = 620, clientH = 708;

    auto* c = new PersonalizeCtx();
    c->hInst = hInst;
    c->applied = applied;
    c->draft = applied;
    c->callbacks = &callbacks;
    c->font = DialogUi::CreateFontPx(14);
    c->smallFont = DialogUi::CreateFontPx(12);
    c->titleFont = DialogUi::CreateFontPx(20, true);
    c->sectionFont = DialogUi::CreateFontPx(14, true);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = L"个性化";
    spec.proc = PersonalizeDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = c;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(c->font);
        DialogUi::DestroyFont(c->smallFont);
        DialogUi::DestroyFont(c->titleFont);
        DialogUi::DestroyFont(c->sectionFont);
        delete c;
        return;
    }
    c->hDlg = hDlg;

    auto label = [&](const wchar_t* text, HFONT f, int x, int y, int w, int h, int role) {
        HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                 x, y, w, h, hDlg, nullptr, hInst, nullptr);
        if (f) SendMessageW(s, WM_SETFONT, (WPARAM)f, TRUE);
        DialogUi::SetTextRole(s, role);
        return s;
    };

    label(L"个性化", c->titleFont, 24, 12, 300, 30, DialogUi::RolePrimary);
    label(L"界面模式、强调色与浏览页壁纸", c->smallFont, 24, 44, 400, 20, DialogUi::RoleSecondary);

    label(L"界面模式", c->sectionFont, 24, 84, 200, 24, DialogUi::RolePrimary);
    c->hModeLight = DialogUi::CreateButton(hDlg, hInst, L"浅色", IDC_MODE_LIGHT, 24, 114, 96, 28,
                                           DialogUi::KindRadio, c->font);
    c->hModeDark = DialogUi::CreateButton(hDlg, hInst, L"深色", IDC_MODE_DARK, 126, 114, 96, 28,
                                          DialogUi::KindRadio, c->font);
    c->hModeSys = DialogUi::CreateButton(hDlg, hInst, L"跟随系统", IDC_MODE_SYSTEM, 228, 114, 132, 28,
                                         DialogUi::KindRadio, c->font);

    label(L"强调色", c->sectionFont, 24, 158, 200, 24, DialogUi::RolePrimary);
    for (int i = 0; i < 4; ++i) {
        c->hPresets[i] = DialogUi::CreateButton(hDlg, hInst, Theme::PresetName(i),
                                                IDC_PRESET_BASE + i, 24 + i * 139, 188, 131, 40,
                                                DialogUi::KindBadge, c->font);
    }
    c->hCustomBtn = DialogUi::CreateButton(hDlg, hInst, L"自定义颜色...", IDC_CUSTOM_COLOR,
                                           24, 236, 200, 38, DialogUi::KindBadge, c->font);
    c->hCustomValue = label(L"", c->smallFont, 236, 246, 220, 20, DialogUi::RoleSecondary);

    label(L"壁纸", c->sectionFont, 24, 298, 200, 24, DialogUi::RolePrimary);
    label(L"壁纸图片", c->font, 24, 334, 80, 26, DialogUi::RoleSecondary);
    c->hWpStatus = CreateWindowExW(0, L"STATIC", L"未设置壁纸",
                                   WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_ENDELLIPSIS,
                                   108, 334, 280, 26, hDlg, nullptr, hInst, nullptr);
    SendMessageW(c->hWpStatus, WM_SETFONT, (WPARAM)c->font, TRUE);
    DialogUi::SetTextRole(c->hWpStatus, DialogUi::RolePrimary);
    c->hWpChoose = DialogUi::CreateButton(hDlg, hInst, L"选择图片...", IDC_WP_CHOOSE,
                                          396, 330, 100, 32, DialogUi::KindPush, c->font);
    c->hWpRemove = DialogUi::CreateButton(hDlg, hInst, L"移除壁纸", IDC_WP_REMOVE,
                                          504, 330, 92, 32, DialogUi::KindPush, c->font);
    c->hWpEnable = DialogUi::CreateButton(hDlg, hInst, L"启用壁纸", IDC_WP_ENABLE,
                                          24, 372, 120, 28, DialogUi::KindCheck, c->font);
    c->hWpHint = label(L"", c->smallFont, 156, 374, 324, 24, DialogUi::RoleSecondary);
    c->hWpAdjust = DialogUi::CreateButton(hDlg, hInst, L"调整壁纸…", IDC_WP_ADJUST,
                                          488, 370, 108, 30, DialogUi::KindPush, c->font);

    label(L"壁纸效果", c->sectionFont, 24, 410, 100, 24, DialogUi::RolePrimary);
    c->hRegion[0] = DialogUi::CreateButton(hDlg, hInst, L"主页", IDC_REGION_BASE,
        128, 404, 94, 28, DialogUi::KindRadio, c->font);
    c->hRegion[1] = DialogUi::CreateButton(hDlg, hInst, L"播放栏", IDC_REGION_BASE + 1,
        224, 404, 102, 28, DialogUi::KindRadio, c->font);
    c->hLblVisible = label(L"壁纸可见度", c->font, 24, 442, 100, 26, DialogUi::RolePrimary);
    c->hVisible = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_FIXEDLENGTH | TBS_NOTICKS,
                                  128, 440, 380, 30, hDlg, (HMENU)(INT_PTR)IDC_WP_VISIBLE, hInst, nullptr);
    SendMessageW(c->hVisible, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(c->hVisible, TBM_SETPOS, TRUE, c->Visibility());
    SendMessageW(c->hVisible, TBM_SETPAGESIZE, 0, 10);
    DialogUi::AttachTrackbar(c->hVisible);
    c->hValVisible = label(L"80%", c->font, 516, 442, 60, 26, DialogUi::RolePrimary);

    c->hVisibilityHint = label(L"", c->smallFont, 132, 470, 250, 22, DialogUi::RoleSecondary);
    label(L"▲ 推荐 80%", c->smallFont, 421, 470, 106, 22, DialogUi::RoleSecondary);

    c->hLblBlur = label(L"模糊程度", c->font, 24, 506, 100, 26, DialogUi::RolePrimary);
    c->hBlur = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_FIXEDLENGTH | TBS_NOTICKS,
                               128, 504, 380, 30, hDlg, (HMENU)(INT_PTR)IDC_WP_BLUR, hInst, nullptr);
    SendMessageW(c->hBlur, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(c->hBlur, TBM_SETPOS, TRUE, c->Blur());
    SendMessageW(c->hBlur, TBM_SETPAGESIZE, 0, 10);
    DialogUi::AttachTrackbar(c->hBlur);
    c->hValBlur = label(L"0%", c->font, 516, 506, 60, 26, DialogUi::RolePrimary);

    label(L"壁纸前景色", c->font, 24, 548, 100, 26, DialogUi::RolePrimary);
    const wchar_t* modes[] = {L"", L"黑色", L"白色", L"自定义…", L"局部取色"};
    const int starts[] = {0, 128, 224, 460, 320};
    for (int i : {1, 2, 4, 3}) {
        c->hFg[i] = DialogUi::CreateButton(hDlg, hInst, modes[i], IDC_FOREGROUND_BASE + i,
            starts[i], 540, i >= 3 ? 136 : 92, 34,
            i == 3 ? DialogUi::KindBadge : DialogUi::KindRadio, c->font);
    }
    label(L"文字效果", c->font, 24, 588, 100, 26, DialogUi::RolePrimary);
    const wchar_t* styles[] = {L"无阴影", L"细描边", L"柔和阴影"};
    for (int i = 0; i < 3; ++i)
        c->hStyle[i] = DialogUi::CreateButton(hDlg, hInst, styles[i], IDC_EFFECT_BASE + i,
            128 + 140*i, 580, 138, 34, DialogUi::KindRadio, c->font);

    c->hWpBar = DialogUi::CreateButton(hDlg, hInst, L"同时覆盖底部播放栏", IDC_WP_BAR,
                                       360, 404, 236, 28, DialogUi::KindCheck, c->font);

    c->hRestore = DialogUi::CreateButton(hDlg, hInst, L"恢复默认", IDC_RESTORE_DEFAULTS,
                                         24, 656, 120, 34, DialogUi::KindPush, c->font);
    c->hOk = DialogUi::CreateButton(hDlg, hInst, L"确定", IDOK, 284, 656, 96, 34,
                                    DialogUi::KindPush, c->font, DialogUi::kFlagPrimary);
    c->hCancel = DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL, 392, 656, 96, 34,
                                        DialogUi::KindPush, c->font);
    c->hApply = DialogUi::CreateButton(hDlg, hInst, L"应用", IDC_APPLY, 500, 656, 96, 34,
                                       DialogUi::KindPush, c->font);

    UpdateControls(c);
    InitDialogDpi(hDlg, false, clientH);
    RunModalDialog(hDlg, owner, nullptr, [](HWND dialog, const MSG& msg) {
        auto* ctx = reinterpret_cast<PersonalizeCtx*>(GetWindowLongPtrW(dialog, GWLP_USERDATA));
        if (!ctx || !ctx->picker.hDlg) return false;
        return msg.message == WM_MOUSEWHEEL || DialogUi::FilterDialogKey(ctx->picker.hDlg, msg);
    });
    UnregisterDialogClass(hInst, kPickerClass);
    UnregisterDialogClass(hInst, DLG_CLASS);
    delete c;
}
