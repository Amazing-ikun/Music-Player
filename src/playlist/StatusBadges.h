// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Theme.h"
#include <algorithm>
#include <cmath>

namespace StatusBadges {
struct Style { COLORREF ink, fill, border; };
struct Palette { Style normal[2], selected[2]; };

// Compare chroma independently of brightness. Near-neutral backgrounds have little influence.
inline double Similarity(COLORREF a, COLORREF b) {
    auto chroma = [](COLORREF c) {
        double r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
        struct Vector { double x, y; };
        return Vector{2*r-g-b, 1.73205*(g-b)};
    };
    auto x = chroma(a), y = chroma(b);
    return (x.x*y.x + x.y*y.y) /
        (std::max(80., std::hypot(x.x,x.y)) * std::max(80., std::hypot(y.x,y.y)));
}

inline Style MakeStyle(COLORREF hue, COLORREF bg) {
    const bool dark = Theme::Luminance(bg) < .32;
    const COLORREF white = RGB(255,255,255);
    COLORREF fill = Theme::Blend(dark ? 0 : white, hue, .17);
    COLORREF ink = hue;
    const double base = Theme::Luminance(fill) + .05;
    for (int step = 1; step <= 10; ++step) {
        double ratio = (Theme::Luminance(ink) + .05) / base;
        if ((dark ? ratio : 1 / ratio) >= 4.5) break;
        ink = Theme::Blend(hue, dark ? white : 0, step * .1);
    }
    return {ink, fill, Theme::Blend(fill, ink, .6)};
}

inline Palette Choose(const Theme::Palette& p, COLORREF wallpaper) {
    constexpr COLORREF pool[]{RGB(40,112,245), RGB(227,128,10), RGB(0,166,190),
        RGB(12,174,122), RGB(150,86,240), RGB(231,176,0), RGB(231,65,117)};
    COLORREF hues[]{pool[0], pool[1]};
    if (wallpaper != CLR_INVALID && !p.highContrast) {
        for (int i = 0; i < 2; ++i) {
            double best = -10;
            for (auto c : pool) {
                double score = (c == pool[i] ? .35 : 0.) - Similarity(c, wallpaper)
                             - .6 * Similarity(c, p.accentOnSurface);
                if (Similarity(c, wallpaper) > .75) score -= 3;
                if (i) score -= 2 * Similarity(c, hues[0]);
                if (score > best) { best = score; hues[i] = c; }
            }
        }
    }
    Palette out{};
    for (int i = 0; i < 2; ++i) {
        out.normal[i] = p.highContrast ? Style{p.text, p.surface, p.text}
            : MakeStyle(hues[i], wallpaper == CLR_INVALID ? p.surface : wallpaper);
        out.selected[i] = p.highContrast ? Style{p.rowSelectedText, p.rowSelectedBg, p.rowSelectedText}
            : MakeStyle(hues[i], p.rowSelectedBg);
    }
    return out;
}

struct Layout {
    const wchar_t* label[2]{};
    int width[2]{}, reserved = 0, height = 0;
    static constexpr int gap = 4;
    void Draw(HDC dc, RECT cell, int x, const Style* styles) const {
        if (!reserved) return;
        int saved = SaveDC(dc);
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        int y = cell.top + (cell.bottom - cell.top - height) / 2;
        for (int i = 0; i < 2; ++i) if (width[i]) {
            x += gap;
            RECT r{x, y, x + width[i], y + height};
            SetDCBrushColor(dc, styles[i].fill);
            SetDCPenColor(dc, styles[i].border);
            RoundRect(dc, r.left, r.top, r.right, r.bottom, height, height);
            SetTextColor(dc, styles[i].ink);
            DrawTextW(dc, label[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            x += width[i];
        }
        RestoreDC(dc, saved);
    }
};

inline Layout Measure(HDC dc, RECT area, bool next, bool stop) {
    if (!next && !stop) return {};
    constexpr const wchar_t* variants[][2]{{L"下一首", L"播完暂停"}, {L"下首", L"播停"}, {L"下", L"停"}};
    for (const auto& labels : variants) {
        Layout result;
        for (int i = 0; i < 2; ++i) if (i ? stop : next) {
            SIZE size{};
            result.label[i] = labels[i];
            GetTextExtentPoint32W(dc, labels[i], lstrlenW(labels[i]), &size);
            result.width[i] = size.cx + 12;
            result.height = std::min(size.cy + 4, area.bottom - area.top - 2);
            result.reserved += Layout::gap + result.width[i];
        }
        if (result.reserved + 24 <= area.right - area.left && result.height > 0) return result;
    }
    return {};
}
}
