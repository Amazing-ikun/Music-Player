// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace LyricLayout {
inline float EdgePadding(float viewport, float rowHeight) {
    return (std::max)(0.0f, (viewport - rowHeight) * 0.5f);
}

template<class Row>
inline float PositionRows(std::vector<Row>& rows, float viewport, bool synced) {
    if (rows.empty()) return 0.0f;
    float y = synced ? EdgePadding(viewport, rows.front().height) : 8.0f;
    for (auto& row : rows) {
        row.top = y;
        y += row.height;
    }
    return y + (synced ? EdgePadding(viewport, rows.back().height) : 10.0f);
}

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
