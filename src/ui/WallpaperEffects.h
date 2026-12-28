// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Theme.h"
#include <algorithm>
#include <cmath>
#include <array>
#include <vector>
#include <cstring>

namespace Wallpaper {

inline void BlurLine(const BYTE* src, BYTE* dst, int count, int stride, int radius) {
    if (radius <= 0) {
        for (int i = 0; i < count; ++i)
            memcpy(dst + (size_t)i * stride, src + (size_t)i * stride, 3);
        return;
    }
    const int window = radius * 2 + 1;
    long long sum[3] = {0, 0, 0};
    auto add = [&](int idx, int sign) {
        idx = std::clamp(idx, 0, count - 1);
        const BYTE* p = src + (size_t)idx * stride;
        sum[0] += sign * p[0]; sum[1] += sign * p[1]; sum[2] += sign * p[2];
    };
    for (int k = -radius; k <= radius; ++k) add(k, 1);
    for (int i = 0; i < count; ++i) {
        BYTE* d = dst + (size_t)i * stride;
        d[0] = (BYTE)((sum[0] + window / 2) / window);
        d[1] = (BYTE)((sum[1] + window / 2) / window);
        d[2] = (BYTE)((sum[2] + window / 2) / window);
        add(i + radius + 1, 1);
        add(i - radius, -1);
    }
}

inline void BlurBgra(BYTE* bits, int w, int h, int radius, int passes) {
    if (!bits || radius <= 0 || w <= 0 || h <= 0) return;
    const int lineMax = std::max(w, h);
    std::vector<BYTE> lineIn((size_t)lineMax * 4), lineOut((size_t)lineMax * 4);
    for (int pass = 0; pass < passes; ++pass) {
        for (int y = 0; y < h; ++y) {
            BYTE* row = bits + (size_t)y * w * 4;
            memcpy(lineIn.data(), row, (size_t)w * 4);
            BlurLine(lineIn.data(), lineOut.data(), w, 4, radius);
            memcpy(row, lineOut.data(), (size_t)w * 4);
        }
        for (int x = 0; x < w; ++x) {
            for (int y = 0; y < h; ++y)
                memcpy(lineIn.data() + (size_t)y * 4, bits + ((size_t)y * w + x) * 4, 4);
            BlurLine(lineIn.data(), lineOut.data(), h, 4, radius);
            for (int y = 0; y < h; ++y)
                memcpy(bits + ((size_t)y * w + x) * 4, lineOut.data() + (size_t)y * 4, 4);
        }
    }
}

inline void BlurRegions(BYTE* pixels, int w, int h, int barTop, int page, int bar) {
    const auto radius = [=](int amount) {
        return amount <= 0 ? 0 : std::clamp((int)std::lround(std::min(w,h) * amount * 0.0006), 1, 80);
    };
    const int a = radius(page), b = radius(bar);
    // Preserve enough original rows above the bar for all three filter passes.
    if (barTop >= h || a == b) {
        if (a) BlurBgra(pixels, w, h, a, 3);
        return;
    }
    const int start = std::max(0, barTop - 3*b);
    const size_t stride = (size_t)w * 4;
    std::vector<BYTE> strip(pixels + start*stride, pixels + h*stride);
    if (a) BlurBgra(pixels, w, h, a, 3);
    if (b) BlurBgra(strip.data(), w, h-start, b, 3);
    memcpy(pixels + barTop*stride, strip.data() + (barTop-start)*stride, (h-barTop)*stride);
}

// At 80% reproduce the old maximum, then crossfade the entire protected
// pixel (including brightness limits and the bar tint) to the source.
inline double Protection(int visibility) {
    return std::clamp((100.0 - visibility) / 20.0, 0.0, 1.0);
}

inline void Composite(const BYTE* src, BYTE* dst, int w, int h, int barTop,
                      int visibility, bool dark, COLORREF base, COLORREF bar, int barVisibility = -1) {
    for (int y = 0; y < h; ++y) {
        const int level = y >= barTop && barVisibility >= 0 ? barVisibility : visibility;
        const double mix = 0.94 * std::clamp(level, 0, 80) / 80.0;
        const double protection = Protection(level);
        const double tint = y >= barTop ? (dark ? 0.68 : 0.56) : 0.0;
        for (int x = 0; x < w; ++x, src += 4, dst += 4) {
            double r = GetRValue(base) + (src[2] - GetRValue(base)) * mix;
            double g = GetGValue(base) + (src[1] - GetGValue(base)) * mix;
            double b = GetBValue(base) + (src[0] - GetBValue(base)) * mix;
            double luma = (0.299 * r + 0.587 * g + 0.114 * b) / 255.0;
            if (dark && luma > 0.30) {
                double k = 0.30 / luma;
                r *= k; g *= k; b *= k;
            } else if (!dark && luma < 0.62) {
                double t = (0.62 - luma) / (1.0 - luma);
                r += (255 - r) * t;
                g += (255 - g) * t;
                b += (255 - b) * t;
            }
            auto channel = [&](double value, BYTE overlay, BYTE original) {
                double masked = value * (1 - tint) + overlay * tint;
                return static_cast<BYTE>(std::lround(original + (masked - original) * protection));
            };
            dst[0] = channel(b, GetBValue(bar), src[0]);
            dst[1] = channel(g, GetGValue(bar), src[1]);
            dst[2] = channel(r, GetRValue(bar), src[2]);
            dst[3] = 255;
        }
    }
}

// Sample a bounded grid. Prefer the foreground with better contrast at
// the majority of locations, so a few specular highlights cannot dominate.
inline COLORREF ChooseForeground(const BYTE* pixels, int stride, RECT area,
                                 const Theme::Prefs& prefs, COLORREF tint = 0, BYTE alpha = 0) {
    constexpr COLORREF black = RGB(0,0,0), white = RGB(255,255,255);
    if (prefs.wallpaperForeground == 1) return black;
    if (prefs.wallpaperForeground == 0 || prefs.wallpaperForeground == 2) return white;
    if (prefs.wallpaperForeground == 3) return prefs.wallpaperColor;
    // Text moves across this cached bitmap during scrolling. Avoid repeated
    // sRGB power conversions on the paint path.
    static const auto linear = [] {
        std::array<double, 256> table{};
        for (int i = 0; i < 256; ++i) table[i] = Theme::Luminance(RGB(i,i,i));
        return table;
    }();
    int votes = 0;
    const int dx = std::max(1L, (area.right - area.left + 15) / 16);
    const int dy = std::max(1L, (area.bottom - area.top + 7) / 8);
    for (int y = area.top + dy / 2; y < area.bottom; y += dy) {
        for (int x = area.left + dx / 2; x < area.right; x += dx) {
            const BYTE* p = pixels + 4 * (y * stride + x);
            COLORREF bg = RGB(p[2], p[1], p[0]);
            if (alpha) bg = Theme::Blend(bg, tint, alpha / 255.0);
            double lum = 0.2126 * linear[GetRValue(bg)] + 0.7152 * linear[GetGValue(bg)]
                       + 0.0722 * linear[GetBValue(bg)];
            votes += (lum + 0.05) / 0.05 >= 1.05 / (lum + 0.05) ? 1 : -1;
        }
    }
    return votes >= 0 ? black : white;
}

} // namespace Wallpaper
