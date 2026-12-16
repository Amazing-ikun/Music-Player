// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#define UNICODE
#define _UNICODE
#include "DialogUi.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <gdiplus.h>

namespace DialogUi {

namespace {
namespace GP = Gdiplus;

const wchar_t kBadgeActiveProp[] = L"MPBadgeActive";
const wchar_t kSwatchColorProp[] = L"MPSwatchColor";
const wchar_t kButtonColorProp[] = L"MPButtonColor";
const wchar_t kCheckedProp[] = L"MPButtonChecked";

GP::Color GpColor(COLORREF c, BYTE a = 255) {
    return GP::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

void AddRoundRect(GP::GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (w <= 0 || h <= 0) return;
    r = std::min(r, std::min(w, h) * 0.5f);
    if (r < 0.5f) {
        path.AddRectangle(GP::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, r * 2, r * 2, 180, 90);
    path.AddArc(x + w - r * 2, y, r * 2, r * 2, 270, 90);
    path.AddArc(x + w - r * 2, y + h - r * 2, r * 2, r * 2, 0, 90);
    path.AddArc(x, y + h - r * 2, r * 2, r * 2, 90, 90);
    path.CloseFigure();
}

void FillRoundRect(HDC dc, const RECT& rc, float radius, COLORREF fill,
                   COLORREF border, float borderWidth) {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    if (!Theme::EnsureGdiplus()) {
        int saved = SaveDC(dc);
        HBRUSH br = CreateSolidBrush(fill);
        HPEN pen = CreatePen(PS_SOLID, 1, border);
        HGDIOBJ oldBr = SelectObject(dc, br);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom,
                  (int)(radius * 2), (int)(radius * 2));
        SelectObject(dc, oldBr);
        SelectObject(dc, oldPen);
        DeleteObject(br);
        DeleteObject(pen);
        RestoreDC(dc, saved);
        return;
    }
    GP::Graphics g(dc);
    g.SetSmoothingMode(GP::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(GP::PixelOffsetModeHalf);
    float x = (float)rc.left, y = (float)rc.top;
    float w = (float)(rc.right - rc.left), h = (float)(rc.bottom - rc.top);
    GP::GraphicsPath path;
    AddRoundRect(path, x, y, w, h, radius);
    GP::SolidBrush brush(GpColor(fill));
    g.FillPath(&brush, &path);
    if (borderWidth > 0.0f) {
        GP::Pen pen(GpColor(border), borderWidth);
        g.DrawPath(&pen, &path);
    }
}

void FillCircle(HDC dc, float cx, float cy, float r, COLORREF fill, COLORREF border, float bw) {
    if (!Theme::EnsureGdiplus() || r <= 0.0f) return;
    GP::Graphics g(dc);
    g.SetSmoothingMode(GP::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(GP::PixelOffsetModeHalf);
    GP::SolidBrush brush(GpColor(fill));
    g.FillEllipse(&brush, cx - r, cy - r, r * 2, r * 2);
    if (bw > 0.0f) {
        GP::Pen pen(GpColor(border), bw);
        g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
    }
}

COLORREF RoleColor(int role) {
    const auto& p = Theme::Current();
    switch (role) {
        case RoleSecondary: return p.textSecondary;
        case RoleAccent:    return p.accentOnSurface;
        case RoleDanger:    return p.danger;
        case RoleMuted:     return p.textDisabled;
        default:            return p.text;
    }
}

void DrawDottedFocus(HDC dc, const RECT& rc, COLORREF color) {
    int saved = SaveDC(dc);
    HPEN pen = CreatePen(PS_DOT, 1, color);
    HGDIOBJ old = SelectObject(dc, pen);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dc, old);
    DeleteObject(pen);
    RestoreDC(dc, saved);
}

void PaintEditBorder(HWND h) {
    RECT wr{};
    GetWindowRect(h, &wr);
    int w = wr.right - wr.left, hgt = wr.bottom - wr.top;
    if (w <= 0 || hgt <= 0) return;
    int t = 1;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_CLIENTEDGE) t = GetSystemMetrics(SM_CXEDGE);
    else if (GetWindowLongW(h, GWL_STYLE) & WS_BORDER) t = GetSystemMetrics(SM_CXBORDER);
    if (t < 1) t = 1;
    const auto& p = Theme::Current();
    COLORREF color = (GetFocus() == h) ? p.accent : p.inputBorder;
    HDC dc = GetWindowDC(h);
    if (!dc) return;
    HBRUSH br = CreateSolidBrush(color);
    RECT top{0, 0, w, t}, bot{0, hgt - t, w, hgt}, left{0, t, t, hgt - t}, right{w - t, t, w, hgt - t};
    FillRect(dc, &top, br);
    FillRect(dc, &bot, br);
    FillRect(dc, &left, br);
    FillRect(dc, &right, br);
    DeleteObject(br);
    ReleaseDC(h, dc);
}

LRESULT CALLBACK EditSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, EditSubProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (msg == WM_NCPAINT) {
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        PaintEditBorder(h);
        return r;
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        RedrawWindow(h, nullptr, nullptr, RDW_FRAME);
        return r;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

LRESULT CALLBACK ListViewSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, ListViewSubProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (msg == WM_NOTIFY) {
        auto* nh = (NMHDR*)lp;
        HWND hdr = ListView_GetHeader(h);
        if (nh && hdr && nh->hwndFrom == hdr && nh->code == NM_CUSTOMDRAW) {
            LRESULT res = 0;
            if (PaintHeaderCustomDraw((NMCUSTOMDRAW*)lp, res)) return res;
        }
    }
    if (msg == WM_ERASEBKGND) {
        HDC dc = (HDC)wp;
        RECT rc{};
        GetClientRect(h, &rc);
        if (dc) FillBackground(dc, rc, Theme::Current().listBg);
        return 1;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

LRESULT CALLBACK HeaderSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, HeaderSubProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND) {
        HDC dc = (HDC)wp;
        RECT rc{};
        GetClientRect(h, &rc);
        if (dc) FillBackground(dc, rc, Theme::Current().headerBg);
        return 1;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

void PaintTrackbar(HWND h, HDC dc) {
    const auto& p = Theme::Current();
    RECT rc{};
    GetClientRect(h, &rc);
    int saved = SaveDC(dc);
    FillBackground(dc, rc, p.surface);
    bool enabled = IsWindowEnabled(h) != FALSE;
    RECT thumb{};
    SendMessageW(h, TBM_GETTHUMBRECT, 0, (LPARAM)&thumb);
    int x = (thumb.left + thumb.right) / 2;
    if (rc.right > 16) x = std::clamp(x, 8, (int)rc.right - 8);
    int y = rc.bottom / 2;
    COLORREF trackCol = enabled ? p.controlPressed : p.divider;
    COLORREF fillCol = enabled ? p.accent : p.textDisabled;
    COLORREF thumbCol = enabled ? p.accent : p.textDisabled;
    if (rc.right > 16) {
        RECT track{6, y - 2, rc.right - 6, y + 2};
        FillRoundRect(dc, track, 2.0f, trackCol, trackCol, 0.0f);
        int pos = (int)SendMessageW(h, TBM_GETPOS, 0, 0);
        int minPos = (int)SendMessageW(h, TBM_GETRANGEMIN, 0, 0);
        if (pos > minPos && x > 6) {
            RECT fill{6, y - 2, x + 1, y + 2};
            FillRoundRect(dc, fill, 2.0f, fillCol, fillCol, 0.0f);
        }
    }
    FillCircle(dc, (float)x, (float)y, 7.0f, thumbCol, thumbCol, 0.0f);
    FillCircle(dc, (float)x, (float)y, 4.2f, p.surface, p.surface, 0.0f);
    RestoreDC(dc, saved);
}

LRESULT CALLBACK TrackbarSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, TrackbarSubProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        PaintTrackbar(h, dc);
        if (msg == WM_PAINT) EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT thumb{};
        SendMessageW(h, TBM_GETTHUMBRECT, 0, (LPARAM)&thumb);
        if (!PtInRect(&thumb, pt)) {
            int minP = (int)SendMessageW(h, TBM_GETRANGEMIN, 0, 0);
            int maxP = (int)SendMessageW(h, TBM_GETRANGEMAX, 0, 0);
            int cur = (int)SendMessageW(h, TBM_GETPOS, 0, 0);
            RECT t{};
            SendMessageW(h, TBM_SETPOS, FALSE, minP);
            SendMessageW(h, TBM_GETTHUMBRECT, 0, (LPARAM)&t);
            int leftCenter = (t.left + t.right) / 2;
            SendMessageW(h, TBM_SETPOS, FALSE, maxP);
            SendMessageW(h, TBM_GETTHUMBRECT, 0, (LPARAM)&t);
            int rightCenter = (t.left + t.right) / 2;
            SendMessageW(h, TBM_SETPOS, FALSE, cur);
            if (rightCenter <= leftCenter) {
                RECT ch{};
                SendMessageW(h, TBM_GETCHANNELRECT, 0, (LPARAM)&ch);
                leftCenter = ch.left;
                rightCenter = ch.right;
            }
            int pos = cur;
            if (rightCenter > leftCenter) {
                double ratio = (double)(pt.x - leftCenter) / (rightCenter - leftCenter);
                ratio = std::clamp(ratio, 0.0, 1.0);
                pos = minP + (int)(ratio * (maxP - minP) + 0.5);
            }
            SendMessageW(h, TBM_SETPOS, TRUE, pos);
            HWND parent = GetParent(h);
            if (parent)
                SendMessageW(parent, WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, pos), (LPARAM)h);
            SetFocus(h);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
    }
    LRESULT r = DefSubclassProc(h, msg, wp, lp);
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE ||
        msg == WM_CAPTURECHANGED || msg == WM_KEYDOWN || msg == WM_MOUSEWHEEL ||
        msg == WM_ENABLE || msg == WM_HSCROLL) {
        InvalidateRect(h, nullptr, FALSE);
    }
    return r;
}

void DrawOwnerButton(const DRAWITEMSTRUCT& d) {
    const auto& p = Theme::Current();
    HWND h = d.hwndItem;
    HDC dc = d.hDC;
    RECT rc = d.rcItem;
    int rawKind = (int)(intptr_t)GetWindowLongPtrW(h, GWLP_USERDATA);
    int type = rawKind & 0x0F;
    int flags = rawKind & ~0x0F;
    bool disabled = (d.itemState & ODS_DISABLED) != 0;
    bool pressed = (d.itemState & ODS_SELECTED) != 0;
    bool focus = (d.itemState & ODS_FOCUS) != 0;
    HFONT font = (HFONT)SendMessageW(h, WM_GETFONT, 0, 0);
    int saved = SaveDC(dc);
    FillBackground(dc, rc, p.surface);

    if (type == KindPush || type == KindBadge) {
        wchar_t buf[256]{};
        GetWindowTextW(h, buf, 256);
        RECT r = rc;
        InflateRect(&r, -1, -1);
        bool primary = (flags & kFlagPrimary) != 0 && type == KindPush;
        bool danger = (flags & kFlagDanger) != 0;
        COLORREF bg, fg, border;
        if (type == KindBadge) {
            bool active = GetPropW(h, kBadgeActiveProp) != nullptr;
            bg = active ? p.barSelBg : p.controlBg;
            fg = active ? p.accentOnSurface : p.text;
            border = active ? p.accent : p.inputBorder;
        } else if (primary || danger) {
            COLORREF base = danger ? p.danger : p.accent;
            bg = disabled ? p.buttonDisabledBg : (pressed ? Theme::Blend(base, RGB(0, 0, 0), 0.16)
                                                          : base);
            fg = disabled ? p.buttonDisabledText : (danger ? RGB(255, 255, 255) : p.accentText);
            border = bg;
        } else {
            bg = disabled ? p.buttonDisabledBg : (pressed ? p.buttonPressed : p.buttonBg);
            fg = disabled ? p.buttonDisabledText : p.buttonText;
            border = p.buttonBorder;
        }
        float bw = (focus || primary || danger) ? 1.5f : 1.0f;
        if (focus && !primary && !danger && type == KindPush) border = p.accent;
        FillRoundRect(dc, r, 6.0f, bg, border, bw);
        if (focus && primary) {
            RECT fr = r;
            InflateRect(&fr, -3, -3);
            DrawDottedFocus(dc, fr, p.accentText);
        }
        HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, fg);
        RECT tr = r;
        HANDLE colProp = (type == KindBadge) ? GetPropW(h, kButtonColorProp) : nullptr;
        if (colProp) {
            COLORREF col = (COLORREF)((uintptr_t)colProp - 1);
            float cy = (r.top + r.bottom) * 0.5f;
            FillCircle(dc, (float)r.left + 14.0f, cy, 8.0f, col, p.inputBorder, 1.0f);
            tr.left += 28;
            DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        } else {
            DrawTextW(dc, buf, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        if (oldFont) SelectObject(dc, oldFont);
    } else if (type == KindCheck || type == KindRadio) {
        wchar_t buf[512]{};
        GetWindowTextW(h, buf, 512);
        bool checked = GetPropW(h, kCheckedProp) != nullptr;
        const int sz = 18;
        int bx = rc.left + 2;
        int by = rc.top + (rc.bottom - rc.top - sz) / 2;
        RECT box{bx, by, bx + sz, by + sz};
        COLORREF accent = disabled ? p.textDisabled : p.accent;
        COLORREF border = checked ? accent : (disabled ? p.textDisabled : p.inputBorder);
        COLORREF fill = checked ? accent : (disabled ? p.buttonDisabledBg : p.inputBg);
        if (type == KindCheck) {
            FillRoundRect(dc, box, 4.0f, fill, border, 1.5f);
            if (checked) {
                int sp = SaveDC(dc);
                HPEN pen = CreatePen(PS_SOLID, 2, disabled ? p.surface : p.accentText);
                HGDIOBJ oldPen = SelectObject(dc, pen);
                MoveToEx(dc, bx + 4, by + 9, nullptr);
                LineTo(dc, bx + 7, by + 12);
                LineTo(dc, bx + 14, by + 5);
                SelectObject(dc, oldPen);
                DeleteObject(pen);
                RestoreDC(dc, sp);
            }
        } else {
            float cx = (float)bx + sz * 0.5f, cy = (float)by + sz * 0.5f;
            FillCircle(dc, cx, cy, sz * 0.5f - 0.5f, p.inputBg, border, 1.5f);
            if (checked) FillCircle(dc, cx, cy, 4.5f, accent, accent, 0.0f);
        }
        RECT tr{box.right + 10, rc.top, rc.right, rc.bottom};
        HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, disabled ? p.textDisabled : p.text);
        DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (oldFont) SelectObject(dc, oldFont);
        if (focus) DrawDottedFocus(dc, tr, p.accent);
    } else if (type == KindSwatch) {
        HANDLE prop = GetPropW(h, kSwatchColorProp);
        COLORREF color = prop ? (COLORREF)((uintptr_t)prop - 1) : p.accent;
        RECT r = rc;
        InflateRect(&r, -1, -1);
        FillRoundRect(dc, r, 5.0f, color, p.inputBorder, 1.0f);
    }
    RestoreDC(dc, saved);
}

}  // namespace

HFONT CreateFontPx(int px, bool bold) {
    return CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
}

void DestroyFont(HFONT& f) {
    if (f) { DeleteObject(f); f = nullptr; }
}

void SetTextRole(HWND ctrl, int role) {
    if (ctrl) SetWindowLongPtrW(ctrl, GWLP_USERDATA, (LONG_PTR)(role + 1));
}

void FillBackground(HDC dc, const RECT& rc, COLORREF color) {
    if (!dc) return;
    int saved = SaveDC(dc);
    HBRUSH br = (HBRUSH)GetStockObject(DC_BRUSH);
    SelectObject(dc, br);
    SetDCBrushColor(dc, color);
    FillRect(dc, &rc, br);
    RestoreDC(dc, saved);
}

HBRUSH HandleCtlColor(UINT msg, WPARAM wp, LPARAM lp) {
    const auto& p = Theme::Current();
    HDC dc = (HDC)wp;
    if (msg == WM_CTLCOLORSTATIC) {
        HWND ctrl = (HWND)lp;
        wchar_t cls[16]{};
        if (ctrl) GetClassNameW(ctrl, cls, 16);
        if (ctrl && _wcsicmp(cls, L"Edit") == 0) {
            SetTextColor(dc, p.inputText);
            SetBkColor(dc, p.inputBg);
            SetDCBrushColor(dc, p.inputBg);
            return (HBRUSH)GetStockObject(DC_BRUSH);
        }
        LONG_PTR v = ctrl ? GetWindowLongPtrW(ctrl, GWLP_USERDATA) : 0;
        int role = v > 0 ? (int)(v - 1) : RolePrimary;
        SetTextColor(dc, RoleColor(role));
        SetBkMode(dc, TRANSPARENT);
        SetBkColor(dc, p.surface);
        SetDCBrushColor(dc, p.surface);
        return (HBRUSH)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
        SetTextColor(dc, p.inputText);
        SetBkColor(dc, p.inputBg);
        SetDCBrushColor(dc, p.inputBg);
        return (HBRUSH)GetStockObject(DC_BRUSH);
    }
    if (msg == WM_CTLCOLORBTN) {
        SetBkColor(dc, p.surface);
        SetDCBrushColor(dc, p.surface);
        return (HBRUSH)GetStockObject(DC_BRUSH);
    }
    return nullptr;
}

void PaintDialogBackground(HWND hwnd, HDC dc) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    FillBackground(dc, rc, Theme::Current().surface);
}

HWND CreateButton(HWND parent, HINSTANCE hi, const wchar_t* text, int id,
                  int x, int y, int w, int h, int kind, HFONT font,
                  int flags, bool tabstop) {
    DWORD style = WS_CHILD | WS_VISIBLE | BS_OWNERDRAW;
    if (tabstop) style |= WS_TABSTOP;
    HWND b = CreateWindowExW(0, L"BUTTON", text, style, x, y, w, h, parent,
                             (HMENU)(INT_PTR)id, hi, nullptr);
    if (!b) return nullptr;
    if (font) SendMessageW(b, WM_SETFONT, (WPARAM)font, TRUE);
    SetWindowLongPtrW(b, GWLP_USERDATA, (LONG_PTR)(kind | flags));
    return b;
}

void SetButtonKind(HWND b, int kind, int flags) {
    if (b) SetWindowLongPtrW(b, GWLP_USERDATA, (LONG_PTR)(kind | flags));
}

void SetBadgeActive(HWND b, bool active) {
    if (!b) return;
    if (active) SetPropW(b, kBadgeActiveProp, (HANDLE)1);
    else RemovePropW(b, kBadgeActiveProp);
    InvalidateRect(b, nullptr, TRUE);
}

void SetButtonColor(HWND b, COLORREF color) {
    if (!b) return;
    SetPropW(b, kButtonColorProp, (HANDLE)((uintptr_t)color + 1));
    InvalidateRect(b, nullptr, TRUE);
}

bool IsChecked(HWND b) {
    return b && GetPropW(b, kCheckedProp) != nullptr;
}

void SetChecked(HWND b, bool on) {
    if (!b) return;
    if (on) SetPropW(b, kCheckedProp, (HANDLE)1);
    else RemovePropW(b, kCheckedProp);
    InvalidateRect(b, nullptr, TRUE);
}

void ToggleCheck(HWND b) {
    if (!b) return;
    SetChecked(b, !IsChecked(b));
}

void SelectRadio(const std::vector<HWND>& group, HWND chosen) {
    for (HWND b : group) if (b) SetChecked(b, b == chosen);
}

HWND CreateSwatch(HWND parent, int x, int y, int w, int h) {
    return CreateButton(parent, GetModuleHandleW(nullptr), L"", 0, x, y, w, h,
                        KindSwatch, nullptr, 0, false);
}

void SetSwatchColor(HWND sw, COLORREF color) {
    if (!sw) return;
    SetPropW(sw, kSwatchColorProp, (HANDLE)((uintptr_t)color + 1));
    InvalidateRect(sw, nullptr, TRUE);
}

void AttachEdit(HWND edit) {
    if (!edit) return;
    SetWindowSubclass(edit, EditSubProc, 0x4544, 0);
    RedrawWindow(edit, nullptr, nullptr, RDW_FRAME);
}

void AttachListView(HWND lv) {
    if (!lv) return;
    SetWindowSubclass(lv, ListViewSubProc, 0x4C56, 0);
    ApplyListViewTheme(lv);
}

void AttachHeader(HWND header) {
    if (!header) return;
    if (!GetPropW(header, L"MPHeaderSubclassed")) {
        SetWindowSubclass(header, HeaderSubProc, 0x4844, 0);
        SetPropW(header, L"MPHeaderSubclassed", (HANDLE)1);
    }
}

void ApplyListViewTheme(HWND lv) {
    if (!lv) return;
    const auto& p = Theme::Current();
    ListView_SetBkColor(lv, p.listBg);
    ListView_SetTextBkColor(lv, p.listBg);
    ListView_SetTextColor(lv, p.text);
    HFONT f = (HFONT)SendMessageW(lv, WM_GETFONT, 0, 0);
    HWND hdr = ListView_GetHeader(lv);
    if (hdr) AttachHeader(hdr);
    if (hdr && f) SendMessageW(hdr, WM_SETFONT, (WPARAM)f, TRUE);
    if (hdr) RedrawWindow(hdr, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE);
    InvalidateRect(lv, nullptr, TRUE);
}

bool PaintHeaderCustomDraw(NMCUSTOMDRAW* cd, LRESULT& result) {
    if (!cd) return false;
    HWND hdr = cd->hdr.hwndFrom;
    const auto& p = Theme::Current();
    DWORD stage = cd->dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        RECT rc{};
        GetClientRect(hdr, &rc);
        FillBackground(cd->hdc, rc, p.headerBg);
        result = CDRF_NOTIFYITEMDRAW;
        return true;
    }
    if ((stage & CDDS_ITEMPREPAINT) == CDDS_ITEMPREPAINT) {
        RECT rc = cd->rc;
        FillBackground(cd->hdc, rc, p.headerBg);
        if (rc.right > rc.left) {
            RECT line{rc.right - 1, rc.top + 6, rc.right, rc.bottom - 6};
            FillBackground(cd->hdc, line, p.headerBorder);
        }
        HDITEMW hdi{};
        hdi.mask = HDI_TEXT | HDI_FORMAT;
        wchar_t buf[256]{};
        hdi.pszText = buf;
        hdi.cchTextMax = 256;
        SendMessageW(hdr, HDM_GETITEMW, cd->dwItemSpec, (LPARAM)&hdi);
        HFONT font = (HFONT)SendMessageW(hdr, WM_GETFONT, 0, 0);
        HGDIOBJ old = font ? SelectObject(cd->hdc, font) : nullptr;
        int saved = SaveDC(cd->hdc);
        SetBkMode(cd->hdc, TRANSPARENT);
        SetTextColor(cd->hdc, p.headerText);
        RECT tr = rc;
        tr.left += 8;
        tr.right -= 8;
        UINT fmt = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (hdi.fmt & HDF_RIGHT) fmt |= DT_RIGHT;
        else if (hdi.fmt & HDF_CENTER) fmt |= DT_CENTER;
        else fmt |= DT_LEFT;
        DrawTextW(cd->hdc, buf, -1, &tr, fmt);
        RestoreDC(cd->hdc, saved);
        if (old) SelectObject(cd->hdc, old);
        result = CDRF_SKIPDEFAULT;
        return true;
    }
    return false;
}

bool HandleListCustomDraw(LPARAM lp, LRESULT& result) {
    auto* hdr = (NMHDR*)lp;
    if (!hdr || hdr->code != NM_CUSTOMDRAW) return false;
    wchar_t cls[32]{};
    GetClassNameW(hdr->hwndFrom, cls, 32);
    if (_wcsicmp(cls, L"SysListView32") != 0) return false;
    auto* d = (NMLVCUSTOMDRAW*)lp;
    const auto& p = Theme::Current();
    DWORD stage = d->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        RECT rc{};
        GetClientRect(hdr->hwndFrom, &rc);
        FillBackground(d->nmcd.hdc, rc, p.listBg);
        if (ListView_GetItemCount(hdr->hwndFrom) == 0) {
            wchar_t msg[64]{};
            GetWindowTextW(hdr->hwndFrom, msg, 64);
            if (!msg[0]) wcscpy(msg, L"暂无数据");
            HFONT f = (HFONT)SendMessageW(hdr->hwndFrom, WM_GETFONT, 0, 0);
            HGDIOBJ old = f ? SelectObject(d->nmcd.hdc, f) : nullptr;
            int saved = SaveDC(d->nmcd.hdc);
            SetBkMode(d->nmcd.hdc, TRANSPARENT);
            SetTextColor(d->nmcd.hdc, p.textSecondary);
            RECT tr = rc;
            DrawTextW(d->nmcd.hdc, msg, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            RestoreDC(d->nmcd.hdc, saved);
            if (old) SelectObject(d->nmcd.hdc, old);
            result = CDRF_SKIPDEFAULT;
            return true;
        }
        d->clrText = p.text;
        d->clrTextBk = p.listBg;
        result = CDRF_NOTIFYITEMDRAW;
        return true;
    }
    auto itemSelected = [&](int row) {
        return row >= 0 &&
               (ListView_GetItemState(hdr->hwndFrom, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;
    };
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int row = (int)d->nmcd.dwItemSpec;
        int sub = d->iSubItem;
        bool sel = itemSelected(row);
        if (sel && sub >= 0) {
            // 选中单元格自绘: 使用主题强调色而非系统高亮色
            HWND lv = hdr->hwndFrom;
            RECT rowRc{}, cell{};
            if (ListView_GetItemRect(lv, row, &rowRc, LVIR_BOUNDS)) {
                if (sub == 0) {
                    cell = rowRc;
                    cell.right = cell.left + ListView_GetColumnWidth(lv, 0);
                } else {
                    ListView_GetSubItemRect(lv, row, sub, LVIR_BOUNDS, &cell);
                }
                if (cell.right > cell.left && cell.bottom > cell.top) {
                    FillBackground(d->nmcd.hdc, cell, p.rowSelectedBg);
                    wchar_t buf[512]{};
                    ListView_GetItemText(lv, row, sub, buf, 512);
                    HFONT font = (HFONT)SendMessageW(lv, WM_GETFONT, 0, 0);
                    HGDIOBJ old = font ? SelectObject(d->nmcd.hdc, font) : nullptr;
                    int saved = SaveDC(d->nmcd.hdc);
                    SetBkMode(d->nmcd.hdc, TRANSPARENT);
                    SetTextColor(d->nmcd.hdc, p.rowSelectedText);
                    RECT tr = cell;
                    tr.left += 6;
                    tr.right -= 4;
                    DrawTextW(d->nmcd.hdc, buf, -1, &tr,
                              DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
                    RestoreDC(d->nmcd.hdc, saved);
                    if (old) SelectObject(d->nmcd.hdc, old);
                }
            }
            result = CDRF_SKIPDEFAULT;
            return true;
        }
        d->clrText = sel ? p.rowSelectedText : p.text;
        d->clrTextBk = sel ? p.rowSelectedBg : p.listBg;
        result = CDRF_NEWFONT;
        return true;
    }
    if ((stage & CDDS_ITEMPREPAINT) == CDDS_ITEMPREPAINT) {
        int row = (int)d->nmcd.dwItemSpec;
        bool sel = itemSelected(row);
        d->clrText = sel ? p.rowSelectedText : p.text;
        d->clrTextBk = sel ? p.rowSelectedBg : p.listBg;
        result = CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
        return true;
    }
    return false;
}

void AttachTrackbar(HWND tb) {
    if (!tb) return;
    SetWindowSubclass(tb, TrackbarSubProc, 0x5452, 0);
}

void DrawButton(const DRAWITEMSTRUCT& d) {
    DrawOwnerButton(d);
}

namespace {
std::vector<HWND> CollectTabOrder(HWND top) {
    std::vector<HWND> order;
    HWND child = GetWindow(top, GW_CHILD);
    // GetWindow 返回 z-order 末端到顶端; 收集后反转为自然顺序
    while (child) {
        if (IsWindowVisible(child) && IsWindowEnabled(child) &&
            (GetWindowLongW(child, GWL_STYLE) & WS_TABSTOP)) {
            wchar_t cls[32]{};
            GetClassNameW(child, cls, 32);
            if (_wcsicmp(cls, L"Static") != 0)
                order.push_back(child);
        }
        child = GetWindow(child, GW_HWNDNEXT);
    }
    std::reverse(order.begin(), order.end());
    return order;
}
}  // namespace

bool MoveDialogFocus(HWND top, bool backward) {
    auto order = CollectTabOrder(top);
    if (order.empty()) return false;
    HWND focus = GetFocus();
    int cur = -1;
    for (size_t i = 0; i < order.size(); ++i)
        if (order[i] == focus) { cur = (int)i; break; }
    int next = cur;
    if (cur < 0) next = backward ? (int)order.size() - 1 : 0;
    else next = (cur + (backward ? -1 : 1) + (int)order.size()) % (int)order.size();
    SetFocus(order[next]);
    return true;
}

void EnableDialogScroll(HWND hDlg, int contentHeight) {
    if (!hDlg) return;
    SetPropW(hDlg, L"MPContentH", (HANDLE)(intptr_t)contentHeight);
    RECT rc{};
    GetClientRect(hDlg, &rc);
    if (contentHeight > rc.bottom) {
        LONG_PTR style = GetWindowLongPtrW(hDlg, GWL_STYLE);
        if (!(style & WS_VSCROLL)) {
            SetWindowLongPtrW(hDlg, GWL_STYLE, style | WS_VSCROLL);
            SetWindowPos(hDlg, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        GetClientRect(hDlg, &rc);
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0;
        si.nMax = contentHeight - 1;
        si.nPage = std::max(1, (int)rc.bottom);
        si.nPos = 0;
        SetScrollInfo(hDlg, SB_VERT, &si, TRUE);
    } else {
        ShowScrollBar(hDlg, SB_VERT, FALSE);
    }
}

int DialogScrollY(HWND hDlg) {
    if (!hDlg) return 0;
    return GetScrollPos(hDlg, SB_VERT);
}

bool HandleDialogScroll(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (!hDlg) return false;
    int contentH = (int)(intptr_t)GetPropW(hDlg, L"MPContentH");
    if (contentH <= 0) return false;
    RECT rc{};
    GetClientRect(hDlg, &rc);
    int page = rc.bottom;
    int maxPos = std::max(0, contentH - page);
    if (maxPos <= 0) return false;
    int pos = GetScrollPos(hDlg, SB_VERT);
    int newPos = pos;
    if (msg == WM_VSCROLL) {
        int code = LOWORD(wp);
        switch (code) {
            case SB_LINEUP: newPos = pos - 28; break;
            case SB_LINEDOWN: newPos = pos + 28; break;
            case SB_PAGEUP: newPos = pos - page; break;
            case SB_PAGEDOWN: newPos = pos + page; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION: newPos = HIWORD(wp); break;
            case SB_TOP: newPos = 0; break;
            case SB_BOTTOM: newPos = maxPos; break;
            default: return false;
        }
    } else if (msg == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        newPos = pos - delta * 60 / WHEEL_DELTA;
    } else {
        return false;
    }
    newPos = std::clamp(newPos, 0, maxPos);
    if (newPos != pos) {
        ScrollWindowEx(hDlg, 0, pos - newPos, nullptr, nullptr, nullptr, nullptr,
                       SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
        SetScrollPos(hDlg, SB_VERT, newPos, TRUE);
        InvalidateRect(hDlg, nullptr, TRUE);
    }
    return true;
}

bool FilterDialogKey(HWND top, const MSG& msg) {
    if (!top || !IsWindow(top)) return false;
    if (msg.message == WM_MOUSEWHEEL && GetPropW(top, L"MPContentH"))
        return HandleDialogScroll(top, msg.message, msg.wParam, msg.lParam);
    if (msg.message != WM_KEYDOWN) return false;
    HWND focus = GetFocus();
    // 焦点不在本对话框内时不拦截
    if (focus && GetAncestor(focus, GA_ROOT) != top) return false;
    if (msg.wParam == VK_TAB) {
        bool backward = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        MoveDialogFocus(top, backward);
        return true;
    }
    if (msg.wParam == VK_RETURN) {
        if (focus) {
            wchar_t cls[32]{};
            GetClassNameW(focus, cls, 32);
            if (_wcsicmp(cls, L"Edit") == 0 &&
                (GetWindowLongW(focus, GWL_STYLE) & ES_MULTILINE))
                return false;
            if (_wcsicmp(cls, L"Button") == 0) {
                SendMessageW(focus, BM_CLICK, 0, 0);
                return true;
            }
        }
        HWND ok = GetDlgItem(top, IDOK);
        if (ok && IsWindowVisible(ok) && IsWindowEnabled(ok)) {
            SendMessageW(ok, BM_CLICK, 0, 0);
            return true;
        }
        return false;
    }
    if (msg.wParam == VK_ESCAPE) {
        SendMessageW(top, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
        return true;
    }
    return false;
}

}  // namespace DialogUi
