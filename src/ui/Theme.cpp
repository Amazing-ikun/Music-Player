// SPDX-License-Identifier: GPL-3.0-only
#include "Theme.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdio>
#include <gdiplus.h>

namespace Theme {

namespace {
Palette g_palette;
Prefs g_prefs;

int Clamp255(double v) {
    if (v < 0.0) return 0;
    if (v > 255.0) return 255;
    return (int)std::lround(v);
}

double LinearChannel(int c) {
    double s = c / 255.0;
    return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
}

double ContrastRatio(COLORREF a, COLORREF b) {
    double la = Luminance(a), lb = Luminance(b);
    if (la < lb) std::swap(la, lb);
    return (la + 0.05) / (lb + 0.05);
}

COLORREF TowardContrast(COLORREF color, COLORREF target, COLORREF surface, double minRatio) {
    COLORREF cur = color;
    for (int i = 0; i < 24; ++i) {
        if (ContrastRatio(cur, surface) >= minRatio) break;
        cur = Blend(cur, target, 0.12);
    }
    return cur;
}
}  // namespace

bool EnsureGdiplus() {
    static ULONG_PTR token = 0;
    static bool tried = false;
    if (!tried) {
        tried = true;
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    return token != 0;
}

int SystemDarkMode() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    LSTATUS st = RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (st != ERROR_SUCCESS) return 0;   // 读取失败回退浅色
    return value == 0 ? 1 : 0;
}

bool HighContrastActive() {
    HIGHCONTRASTW hc{sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
           (hc.dwFlags & HCF_HIGHCONTRASTON);
}

const wchar_t* PresetName(int preset) {
    switch (preset) {
        case 0: return L"蔚蓝";
        case 1: return L"青绿";
        case 2: return L"紫罗兰";
        case 3: return L"暖琥珀";
        case 4: return L"自定义";
        default: return L"蔚蓝";
    }
}

COLORREF PresetColor(int preset) {
    switch (preset) {
        case 0: return RGB(7, 90, 255);
        case 1: return RGB(0, 127, 119);
        case 2: return RGB(119, 85, 200);
        case 3: return RGB(166, 90, 18);
        case 4: return RGB(0, 127, 119);
        default: return RGB(0, 127, 119);
    }
}

COLORREF Blend(COLORREF a, COLORREF b, double t) {
    if (t <= 0.0) return a;
    if (t >= 1.0) return b;
    return RGB(Clamp255(GetRValue(a) * (1.0 - t) + GetRValue(b) * t),
               Clamp255(GetGValue(a) * (1.0 - t) + GetGValue(b) * t),
               Clamp255(GetBValue(a) * (1.0 - t) + GetBValue(b) * t));
}

double Luminance(COLORREF c) {
    return 0.2126 * LinearChannel(GetRValue(c)) +
           0.7152 * LinearChannel(GetGValue(c)) +
           0.0722 * LinearChannel(GetBValue(c));
}

COLORREF ContrastText(COLORREF bg) {
    const COLORREF dark = RGB(18, 20, 26);
    const COLORREF light = RGB(255, 255, 255);
    return ContrastRatio(RGB(0, 0, 0), bg) >= 1.0 &&
           ContrastRatio(dark, bg) >= ContrastRatio(light, bg) ? dark : light;
}

HintColors VolumeHintColors(const Palette& palette, bool nowPlaying) {
    if (palette.highContrast)
        return {GetSysColor(COLOR_INFOBK), GetSysColor(COLOR_INFOTEXT)};
    // The hint has an opaque background even when the bar shows a wallpaper.
    const auto bg = nowPlaying ? RGB(44, 49, 64) : palette.barBg;
    return {bg, ContrastText(bg)};
}

COLORREF AdjustAccent(COLORREF base, bool darkTheme) {
    COLORREF bg = darkTheme ? RGB(18, 20, 26) : RGB(255, 255, 255);
    COLORREF c = base;
    // 极端颜色保护: 深色主题下近黑强调色需提亮, 浅色主题下近白强调色需压暗
    if (darkTheme) {
        if (ContrastRatio(c, bg) < 1.8) c = Blend(c, RGB(255, 255, 255), 0.35);
    } else {
        if (ContrastRatio(c, bg) < 1.35) c = Blend(c, RGB(0, 0, 0), 0.18);
    }
    return c;
}

Palette Build(const Prefs& prefs, bool systemDark, bool highContrast) {
    Palette p;
    if (highContrast) {
        p.highContrast = true;
        p.dark = systemDark != 0;
        p.accent = GetSysColor(COLOR_HIGHLIGHT);
        p.accentHover = p.accent;
        p.accentPressed = p.accent;
        p.accentText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        p.accentOnSurface = GetSysColor(COLOR_HOTLIGHT);
        p.accentSoft = GetSysColor(COLOR_HIGHLIGHT);

        p.windowBg = GetSysColor(COLOR_WINDOW);
        p.topBg = GetSysColor(COLOR_WINDOW);
        p.sidebarBg = GetSysColor(COLOR_BTNFACE);
        p.sidebarActiveBg = GetSysColor(COLOR_HIGHLIGHT);
        p.sidebarHoverBg = GetSysColor(COLOR_BTNFACE);
        p.sidebarText = GetSysColor(COLOR_BTNTEXT);
        p.sidebarActiveText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        p.sidebarSubText = GetSysColor(COLOR_GRAYTEXT);

        p.barBg = GetSysColor(COLOR_BTNFACE);
        p.barBorder = GetSysColor(COLOR_BTNSHADOW);
        p.barText = GetSysColor(COLOR_BTNTEXT);
        p.barSubText = GetSysColor(COLOR_BTNTEXT);
        p.barTrack = GetSysColor(COLOR_BTNSHADOW);
        p.barSelBg = GetSysColor(COLOR_HIGHLIGHT);
        p.barSelText = GetSysColor(COLOR_HIGHLIGHTTEXT);

        p.text = GetSysColor(COLOR_WINDOWTEXT);
        p.textSecondary = GetSysColor(COLOR_WINDOWTEXT);
        p.textDisabled = GetSysColor(COLOR_GRAYTEXT);
        p.listBg = GetSysColor(COLOR_WINDOW);
        p.rowHoverBg = GetSysColor(COLOR_BTNFACE);
        p.rowSelectedBg = GetSysColor(COLOR_HIGHLIGHT);
        p.rowSelectedText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        p.headerBg = GetSysColor(COLOR_BTNFACE);
        p.headerText = GetSysColor(COLOR_BTNTEXT);
        p.headerBorder = GetSysColor(COLOR_BTNSHADOW);

        p.surface = GetSysColor(COLOR_WINDOW);
        p.surfaceAlt = GetSysColor(COLOR_BTNFACE);
        p.inputBg = GetSysColor(COLOR_WINDOW);
        p.inputText = GetSysColor(COLOR_WINDOWTEXT);
        p.inputBorder = GetSysColor(COLOR_WINDOWFRAME);
        p.border = GetSysColor(COLOR_BTNSHADOW);
        p.divider = GetSysColor(COLOR_BTNSHADOW);

        p.buttonBg = GetSysColor(COLOR_BTNFACE);
        p.buttonHover = GetSysColor(COLOR_BTNFACE);
        p.buttonPressed = GetSysColor(COLOR_BTNSHADOW);
        p.buttonText = GetSysColor(COLOR_BTNTEXT);
        p.buttonDisabledBg = GetSysColor(COLOR_BTNFACE);
        p.buttonDisabledText = GetSysColor(COLOR_GRAYTEXT);
        p.buttonBorder = GetSysColor(COLOR_BTNSHADOW);
        p.controlBg = GetSysColor(COLOR_BTNFACE);
        p.controlHover = GetSysColor(COLOR_BTNFACE);
        p.controlPressed = GetSysColor(COLOR_BTNSHADOW);
        p.danger = GetSysColor(COLOR_HOTLIGHT);
        return p;
    }

    bool dark = (prefs.mode == 1) || (prefs.mode == 2 && systemDark != 0);
    p.dark = dark;
    COLORREF baseAccent = prefs.accentPreset == 4 ? prefs.accentCustom : PresetColor(prefs.accentPreset);
    if (prefs.accentPreset < 0 || prefs.accentPreset > 4) baseAccent = PresetColor(1);
    p.accent = AdjustAccent(baseAccent, dark);
    p.accentHover = Blend(p.accent, dark ? RGB(255, 255, 255) : RGB(255, 255, 255), dark ? 0.16 : 0.12);
    p.accentPressed = Blend(p.accent, RGB(0, 0, 0), dark ? 0.18 : 0.14);
    p.accentText = ContrastText(p.accent);

    if (!dark) {
        p.windowBg = RGB(255, 255, 255);
        p.topBg = RGB(255, 255, 255);
        p.sidebarBg = RGB(238, 243, 250);
        p.sidebarActiveBg = Blend(RGB(255, 255, 255), p.accent, 0.22);
        p.sidebarHoverBg = Blend(p.sidebarBg, p.accent, 0.08);
        p.sidebarText = RGB(28, 39, 55);
        p.sidebarSubText = RGB(88, 98, 117);
        p.sidebarActiveText = TowardContrast(p.accent, RGB(0, 0, 0), p.sidebarActiveBg, 4.5);

        p.barBg = RGB(249, 250, 252);
        p.barBorder = RGB(228, 233, 240);
        p.barText = RGB(20, 23, 28);
        p.barSubText = RGB(88, 98, 117);
        p.barTrack = RGB(214, 220, 230);
        p.barSelBg = Blend(p.barBg, p.accent, 0.18);
        p.barSelText = TowardContrast(p.accent, RGB(0, 0, 0), p.barSelBg, 4.5);

        p.text = RGB(20, 23, 28);
        p.textSecondary = RGB(88, 98, 117);
        p.textDisabled = RGB(149, 155, 167);
        p.listBg = RGB(255, 255, 255);
        p.rowHoverBg = Blend(RGB(255, 255, 255), p.accent, 0.06);
        p.rowSelectedBg = p.accent;
        p.rowSelectedText = p.accentText;
        p.headerBg = RGB(248, 249, 251);
        p.headerText = RGB(20, 23, 28);
        p.headerBorder = RGB(224, 230, 238);

        p.surface = RGB(255, 255, 255);
        p.surfaceAlt = RGB(245, 247, 250);
        p.inputBg = RGB(255, 255, 255);
        p.inputText = RGB(20, 23, 28);
        p.inputBorder = RGB(205, 213, 224);
        p.border = RGB(221, 227, 235);
        p.divider = RGB(236, 240, 245);

        p.buttonBg = RGB(255, 255, 255);
        p.buttonHover = RGB(244, 247, 252);
        p.buttonPressed = RGB(230, 236, 246);
        p.buttonText = RGB(20, 23, 28);
        p.buttonDisabledBg = RGB(244, 246, 249);
        p.buttonDisabledText = RGB(160, 167, 178);
        p.buttonBorder = RGB(200, 208, 220);
        p.controlBg = RGB(249, 250, 252);
        p.controlHover = Blend(RGB(249, 250, 252), p.accent, 0.08);
        p.controlPressed = Blend(RGB(239, 242, 247), p.accent, 0.16);
        p.danger = RGB(196, 48, 48);
    } else {
        p.windowBg = RGB(18, 20, 26);
        p.topBg = RGB(22, 25, 33);
        p.sidebarBg = RGB(22, 26, 35);
        p.sidebarActiveBg = Blend(p.sidebarBg, p.accent, 0.30);
        p.sidebarHoverBg = Blend(p.sidebarBg, p.accent, 0.12);
        p.sidebarText = RGB(214, 222, 236);
        p.sidebarSubText = RGB(150, 160, 178);
        p.sidebarActiveText = ContrastText(p.sidebarActiveBg);

        p.barBg = RGB(28, 32, 42);
        p.barBorder = RGB(45, 52, 66);
        p.barText = RGB(238, 242, 250);
        p.barSubText = RGB(166, 176, 194);
        p.barTrack = RGB(72, 80, 98);
        p.barSelBg = Blend(p.barBg, p.accent, 0.24);
        p.barSelText = ContrastText(p.barSelBg);

        p.text = RGB(232, 236, 245);
        p.textSecondary = RGB(160, 170, 188);
        p.textDisabled = RGB(100, 109, 126);
        p.listBg = RGB(18, 20, 26);
        p.rowHoverBg = RGB(29, 34, 45);
        p.rowSelectedBg = p.accent;
        p.rowSelectedText = p.accentText;
        p.headerBg = RGB(26, 30, 39);
        p.headerText = RGB(220, 226, 238);
        p.headerBorder = RGB(46, 53, 67);

        p.surface = RGB(24, 28, 37);
        p.surfaceAlt = RGB(30, 34, 45);
        p.inputBg = RGB(28, 32, 42);
        p.inputText = RGB(232, 236, 245);
        p.inputBorder = RGB(62, 70, 86);
        p.border = RGB(48, 55, 70);
        p.divider = RGB(40, 46, 59);

        p.buttonBg = RGB(34, 39, 51);
        p.buttonHover = RGB(44, 51, 66);
        p.buttonPressed = RGB(54, 62, 80);
        p.buttonText = RGB(232, 236, 245);
        p.buttonDisabledBg = RGB(27, 31, 40);
        p.buttonDisabledText = RGB(96, 105, 122);
        p.buttonBorder = RGB(58, 66, 83);
        p.controlBg = RGB(26, 30, 39);
        p.controlHover = RGB(34, 39, 51);
        p.controlPressed = RGB(44, 51, 66);
        p.danger = RGB(238, 112, 112);
    }

    // 强调色文字/图标在表面上的可读性
    COLORREF surf = dark ? p.sidebarBg : p.windowBg;
    p.accentOnSurface = TowardContrast(p.accent, dark ? RGB(255, 255, 255) : RGB(0, 0, 0),
                                       surf, dark ? 4.0 : 3.5);
    p.accentSoft = Blend(dark ? p.surfaceAlt : p.windowBg, p.accent, dark ? 0.30 : 0.18);
    if (prefs.mode != 0 && prefs.mode != 1 && prefs.mode != 2) {
        // 未知枚举回退浅色 (防御性)
        Prefs fallback = prefs;
        fallback.mode = 0;
        return Build(fallback, systemDark, highContrast);
    }
    return p;
}

void SetCurrentRuntime(const Prefs& prefs, bool systemDark, bool highContrast) {
    g_prefs = prefs;
    g_palette = Build(prefs, systemDark, highContrast);
}

const Palette& Current() { return g_palette; }
const Prefs& CurrentPrefs() { return g_prefs; }
bool IsDark() { return g_palette.dark; }
bool IsHighContrast() { return g_palette.highContrast; }

void NotifyDialogs() {
    struct Ctx { DWORD tid; } ctx{GetCurrentThreadId()};
    EnumThreadWindows(ctx.tid, [](HWND h, LPARAM lp) -> BOOL {
        if (GetPropW(h, L"MusicPlayerThemedDialog"))
            PostMessageW(h, kMsgThemeChanged, 0, 0);
        return TRUE;
    }, 0);
}

static void DrawShadow(HDC dc, const wchar_t* text, int count, RECT rect, UINT format) {
    // Rasterize only the visible portion, including for long scrolling titles.
    RECT clip{}, area{};
    if (!GetClipBox(dc, &clip) || !IntersectRect(&area, &rect, &clip)) return;
    InflateRect(&area, 3, 3);
    const int w = area.right - area.left, h = area.bottom - area.top;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC mask = CreateCompatibleDC(dc);
    if (!mask) return;
    HBITMAP bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        auto old = SelectObject(mask, bmp);
        auto font = SelectObject(mask, GetCurrentObject(dc, OBJ_FONT));
        PatBlt(mask, 0, 0, w, h, BLACKNESS);
        SetBkMode(mask, TRANSPARENT);
        SetTextColor(mask, RGB(255,255,255));
        OffsetRect(&rect, -area.left, -area.top);
        DrawTextW(mask, text, count, &rect, format);
        GdiFlush();
        // Separable 5-tap Gaussian approximation, black premultiplied BGRA.
        auto pixels = static_cast<DWORD*>(bits);
        std::vector<BYTE> tmp(w * h);
        for (int y = 0; y < h; ++y) {
            for (int i = y*w + 2; i < (y+1)*w - 2; ++i)
                tmp[i] = (GetGValue(pixels[i-2]) + 4*GetGValue(pixels[i-1]) +
                          6*GetGValue(pixels[i]) + 4*GetGValue(pixels[i+1]) + GetGValue(pixels[i+2])) / 16;
        }
        std::fill_n(pixels, w*h, 0);
        for (int i = 2*w; i < (h-2)*w; ++i) {
            DWORD alpha = (tmp[i-2*w] + 4*tmp[i-w] + 6*tmp[i] + 4*tmp[i+w] + tmp[i+2*w]) / 16;
            pixels[i] = alpha << 24;
        }
        AlphaBlend(dc, area.left, area.top + 1, w, h, mask, 0, 0, w, h, {AC_SRC_OVER,0,210,AC_SRC_ALPHA});
        SelectObject(mask, font);
        SelectObject(mask, old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mask);
}

void DrawLabel(int style, HDC dc, const wchar_t* text, int count, RECT* rect, UINT format) {
    if (style == 2 && count && text && *text) DrawShadow(dc, text, count, *rect, format);
    if (style == 1 && count && text && *text) {
        // Offset identical layouts so ellipses and scrolling stay aligned.
        static constexpr POINT offsets[] = {{-1,0},{1,0},{0,-1},{0,1}};
        COLORREF original = SetTextColor(dc, RGB(0,0,0));
        for (POINT offset : offsets) {
            RECT edge = *rect;
            OffsetRect(&edge, offset.x, offset.y);
            DrawTextW(dc, text, count, &edge, format);
        }
        SetTextColor(dc, original);
    }
    DrawTextW(dc, text, count, rect, format);
}

void AlphaFillRect(HDC dc, const RECT& rc, COLORREF color, BYTE alpha) {
    if (!dc || rc.right <= rc.left || rc.bottom <= rc.top || alpha == 0) return;
    HDC mem = CreateCompatibleDC(dc);
    if (!mem) return;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = 1;
    bmi.bmiHeader.biHeight = -1;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        return;
    }
    BYTE* p = (BYTE*)bits;
    p[0] = GetBValue(color);
    p[1] = GetGValue(color);
    p[2] = GetRValue(color);
    p[3] = 255;
    HGDIOBJ old = SelectObject(mem, bmp);
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = 0;
    AlphaBlend(dc, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
               mem, 0, 0, 1, 1, bf);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

}  // namespace Theme
