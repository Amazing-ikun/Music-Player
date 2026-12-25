// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include "LyricMatch.h"
#include "TextFile.h"
#include <algorithm>
#include <cmath>

namespace LyricOffset {
constexpr int limit = 10000, step = 250;
inline int Adjust(int value, int direction) {
    return direction ? std::clamp(value + direction * step, -limit, limit) : 0;
}
inline std::wstring Label(int value) {
    auto n = std::abs(value);
    return std::wstring(value < 0 ? L"−" : value > 0 ? L"+" : L"") +
        std::to_wstring(n / 1000) + L"." + std::to_wstring(n / 100 % 10) +
        std::to_wstring(n / 10 % 10) + L" s";
}
inline double Query(double audio, int value) { return audio + value / 1000.0; }
inline double Target(double stampMs, double fileSeconds, int value, double length) {
    return std::clamp((stampMs - value) / 1000.0 + fileSeconds, 0.0, length);
}

class Store {
    std::map<std::wstring, int, LyricMatch::Less> values;
    bool dirty = false;
public:
    void Load(const std::wstring& file) {
        values.clear();
        dirty = false;
        for (auto& line : ReadLinesAuto(file)) {
            auto i = line.find(L'|');
            if (!i || i == line.npos) continue;
            wchar_t* end{};
            long n = wcstol(line.c_str() + i + 1, &end, 10);
            if (!*end && n && n >= -limit && n <= limit && n % step == 0)
                values[line.substr(0, i)] = (int)n;
        }
    }
    int Get(const std::wstring& path) const {
        auto it = values.find(path);
        return it == values.end() ? 0 : it->second;
    }
    void Set(const std::wstring& path, int value) {
        if (value) values[path] = value;
        else values.erase(path);
        dirty = true;
    }
    bool Save(const std::wstring& file) {
        if (!dirty) return true;
        std::wstring data;
        for (auto& [key, n] : values) data += key + L"|" + std::to_wstring(n) + L"\n";
        auto bytes = WideToUtf8(data);
        if ((!data.empty() && bytes.empty()) || !WriteAtomicFile(file, bytes)) return false;
        dirty = false;
        return true;
    }
};
}
