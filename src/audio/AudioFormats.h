// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include <string_view>
#include <cwctype>

namespace AudioFormats {
inline constexpr std::wstring_view M4A = L".m4a";
inline constexpr std::wstring_view Extensions[] = {L".mp3", L".flac", L".wav", M4A};

inline bool Supports(std::wstring_view ext) {
    for (auto known : Extensions) {
        if (known.size() != ext.size()) continue;
        size_t i = 0;
        while (i < ext.size() && std::towlower(ext[i]) == known[i]) ++i;
        if (i == ext.size()) return true;
    }
    return false;
}

inline std::wstring Patterns() {
    std::wstring patterns;
    for (auto ext : Extensions) {
        if (!patterns.empty()) patterns += L';';
        patterns += L'*';
        patterns += ext;
    }
    return patterns;
}

inline std::wstring FileFilter() {
    const auto patterns = Patterns();
    std::wstring filter = L"音频文件 (" + patterns + L")";
    // OPENFILENAME 的各字段用 NUL 分隔，c_str() 补上最后一个 NUL。
    filter += L'\0';
    filter += patterns;
    filter += L'\0';
    filter += L"所有文件 (*.*)";
    filter += L'\0';
    filter += L"*.*";
    filter += L'\0';
    return filter;
}
}
