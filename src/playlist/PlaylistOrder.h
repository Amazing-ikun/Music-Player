// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "PlaylistManager.h"
#include <windows.h>
#include <algorithm>
#include <numeric>

namespace PlaylistOrder {
enum class Group { Number, Latin, Kana, Han, Other };

inline Group Classify(const std::wstring& text) {
    if (text.empty()) return Group::Other;
    auto c = text.front();
    if ((c >= L'0' && c <= L'9') || (c >= L'０' && c <= L'９')) return Group::Number;
    if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
        (c >= L'Ａ' && c <= L'Ｚ') || (c >= L'ａ' && c <= L'ｚ')) return Group::Latin;
    if ((c >= 0x3041 && c <= 0x3096) || (c >= 0x30a1 && c <= 0x30fa) ||
        (c >= 0xff66 && c <= 0xff9d)) return Group::Kana;
    if ((c >= 0x3400 && c <= 0x4dbf) || (c >= 0x4e00 && c <= 0x9fff) ||
        (c >= 0xf900 && c <= 0xfaff)) return Group::Han;
    return Group::Other;
}

inline int Compare(const std::wstring& a, const std::wstring& b) {
    auto group = Classify(a), other = Classify(b);
    if (group != other) return group < other ? -1 : 1;
    if (group == Group::Other) return 0; // Keep source order within this group.
    auto locale = group == Group::Kana ? L"ja-JP" : group == Group::Han ? L"zh-CN" : L"en-US";
    DWORD flags = NORM_IGNORECASE | NORM_IGNOREWIDTH | SORT_DIGITSASNUMBERS;
    if (group == Group::Kana) flags |= NORM_IGNOREKANATYPE;
    int result = CompareStringEx(locale, flags, a.c_str(), -1, b.c_str(), -1, nullptr, nullptr, 0);
    return result ? result - CSTR_EQUAL : a.compare(b);
}

inline void Build(std::vector<int>& order, const std::vector<SongInfo>& songs,
                  int column, bool ascending) {
    order.resize(songs.size());
    std::iota(order.begin(), order.end(), 0);
    if (column < 0) return;
    std::stable_sort(order.begin(), order.end(), [&](int i, int j) {
        if (!ascending) std::swap(i, j);
        const auto& a = songs[i];
        const auto& b = songs[j];
        switch (column) {
        case 1: return Compare(a.title, b.title) < 0;
        case 2: return Compare(a.artist, b.artist) < 0;
        case 3: return Compare(a.album, b.album) < 0;
        case 4: return a.duration < b.duration;
        default: return i < j;
        }
    });
}
}
