// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "LoudnessCache.h"
#include "TextFile.h"

#include <cstdio>
#include <cstdlib>
#include <utility>

LoudnessCache::LoudnessCache(std::wstring filePath)
    : m_filePath(std::move(filePath)) {}

std::wstring LoudnessCache::ResolvePath() const {
    return m_filePath.empty() ? DataFile(L"loudness") : m_filePath;
}

void LoudnessCache::EnsureLoaded() {
    if (!m_loaded) Load();
}

bool LoudnessCache::Load() {
    m_loaded = true;
    m_entries.clear();

    std::wstring text = ReadTextAuto(ResolvePath());
    if (text.empty()) return false;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find(L'\n', pos);
        if (nl == std::wstring::npos) nl = text.size();
        std::wstring line = text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == L'\r') line.pop_back();

        if (!line.empty()) {
            // 格式: lufs<TAB>size<TAB>timeHigh<TAB>timeLow<TAB>path(UTF-8)
            size_t t1 = line.find(L'\t');
            size_t t2 = (t1 == std::wstring::npos) ? std::wstring::npos : line.find(L'\t', t1 + 1);
            size_t t3 = (t2 == std::wstring::npos) ? std::wstring::npos : line.find(L'\t', t2 + 1);
            size_t t4 = (t3 == std::wstring::npos) ? std::wstring::npos : line.find(L'\t', t3 + 1);
            if (t4 != std::wstring::npos) {
                LoudnessEntry e;
                e.lufs = _wtof(line.substr(0, t1).c_str());
                e.size = _wcstoui64(line.substr(t1 + 1, t2 - t1 - 1).c_str(), nullptr, 10);
                e.mtimeHigh = (uint32_t)wcstoul(
                    line.substr(t2 + 1, t3 - t2 - 1).c_str(), nullptr, 10);
                e.mtimeLow = (uint32_t)wcstoul(
                    line.substr(t3 + 1, t4 - t3 - 1).c_str(), nullptr, 10);

                std::wstring path = line.substr(t4 + 1);
                if (!path.empty()) m_entries[path] = e;
            }
        }
        pos = nl + 1;
    }
    return true;
}

bool LoudnessCache::Get(const std::wstring& trackPath, uint64_t size,
                        uint32_t mtimeHigh, uint32_t mtimeLow, double& lufs) {
    EnsureLoaded();
    auto it = m_entries.find(trackPath);
    if (it == m_entries.end()) return false;
    if (it->second.size != size) return false;
    if (it->second.mtimeHigh != mtimeHigh) return false;
    if (it->second.mtimeLow != mtimeLow) return false;
    lufs = it->second.lufs;
    return true;
}

void LoudnessCache::Put(const std::wstring& trackPath, double lufs, uint64_t size,
                        uint32_t mtimeHigh, uint32_t mtimeLow) {
    EnsureLoaded();
    LoudnessEntry e;
    e.lufs = lufs;
    e.size = size;
    e.mtimeHigh = mtimeHigh;
    e.mtimeLow = mtimeLow;
    m_entries[trackPath] = e;
    Save();
}

bool LoudnessCache::Save() const {
    std::wstring all;
    all.reserve(m_entries.size() * 96);
    for (const auto& kv : m_entries) {
        wchar_t tmp[128];
        swprintf(tmp, 128, L"%.2f\t%llu\t%lu\t%lu\t",
                 kv.second.lufs,
                 (unsigned long long)kv.second.size,
                 (unsigned long)kv.second.mtimeHigh,
                 (unsigned long)kv.second.mtimeLow);
        all += tmp;
        all += kv.first;
        all += L"\n";
    }
    return WriteTextUtf8(ResolvePath(), all);
}
