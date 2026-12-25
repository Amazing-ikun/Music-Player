// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace LyricLayout {
inline void Configure(Gdiplus::Graphics& g, Gdiplus::StringFormat& fmt) {
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    fmt.SetAlignment(Gdiplus::StringAlignmentNear);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
    fmt.SetTrimming(Gdiplus::StringTrimmingNone);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoClip);
}

inline float MeasureTextHeight(Gdiplus::Graphics& g, const std::wstring& text, const Gdiplus::Font& font,
                        float width, const Gdiplus::StringFormat& fmt) {
    if (text.empty()) return 0.0f;
    Gdiplus::RectF layout(0.0f, 0.0f, std::max(1.0f, width), 10000.0f);
    Gdiplus::RectF out(0.0f, 0.0f, 0.0f, 0.0f);
    g.MeasureString(text.c_str(), (INT)text.size(), &font, layout, &fmt, &out);
    return std::ceil(out.Height);
}

inline float MainHeight(Gdiplus::Graphics& g, const std::wstring& text,
                        const Gdiplus::Font& regular, const Gdiplus::Font& bold,
                        float width, const Gdiplus::StringFormat& fmt) {
    return std::max(MeasureTextHeight(g, text, regular, width, fmt),
                    MeasureTextHeight(g, text, bold, width, fmt));
}
}
