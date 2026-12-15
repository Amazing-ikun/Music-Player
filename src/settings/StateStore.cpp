// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "StateStore.h"
#include "TextFile.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <utility>

StateStore::StateStore() : m_dataDir(GetDataDirectory()) {}

StateStore::StateStore(std::wstring dataDir) : m_dataDir(std::move(dataDir)) {
    // 统一去掉结尾分隔符, File() 自己补一个反斜杠
    while (!m_dataDir.empty() &&
           (m_dataDir.back() == L'\\' || m_dataDir.back() == L'/')) {
        m_dataDir.pop_back();
    }
}

std::wstring StateStore::File(const wchar_t* name) const {
    return m_dataDir + L"\\" + name + L".mpdf";
}

std::vector<std::wstring> StateStore::LoadPlaylist() const {
    std::vector<std::wstring> paths;
    for (const std::wstring& line : ReadLinesAuto(File(L"playlist"))) {
        if (GetFileAttributesW(line.c_str()) != INVALID_FILE_ATTRIBUTES)
            paths.push_back(line);
    }
    return paths;
}

void StateStore::SavePlaylist(const std::vector<std::wstring>& paths) const {
    if (paths.empty()) return;   // 与旧行为一致: 空歌单不覆盖已有文件
    ReplacePlaylist(paths);
}

bool StateStore::ReplacePlaylist(const std::vector<std::wstring>& paths) const {
    std::wstring text;
    for (const auto& path : paths) text += path + L"\n";
    return WriteAtomicFile(File(L"playlist"), WideToUtf8(text));
}

std::map<std::wstring, int> StateStore::LoadPlayCount() const {
    std::map<std::wstring, int> counts;
    for (const std::wstring& line : ReadLinesAuto(File(L"playcount"))) {
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring path = line.substr(0, eq);
        int count = _wtoi(line.substr(eq + 1).c_str());
        if (!path.empty() && count > 0) counts[path] = count;
    }
    return counts;
}

void StateStore::SavePlayCount(const std::map<std::wstring, int>& counts) const {
    if (counts.empty()) return;   // 与旧行为一致
    std::wstring text;
    for (const auto& entry : counts)
        text += entry.first + L"=" + std::to_wstring(entry.second) + L"\n";
    WriteTextUtf8(File(L"playcount"), text);
}

std::uint64_t StateStore::LoadView() const {
    return wcstoull(ReadTextAuto(File(L"lastview")).c_str(), nullptr, 10);
}
void StateStore::SaveView(std::uint64_t id) const {
    WriteTextUtf8(File(L"lastview"), std::to_wstring(id));
}

std::optional<PlaybackProgress> StateStore::LoadProgress() const {
    std::vector<std::wstring> lines = ReadLinesAuto(File(L"lastsong"));
    if (lines.size() < 2) return std::nullopt;

    PlaybackProgress p;
    p.index = _wtoi(lines[0].c_str());
    p.position = _wtof(lines[1].c_str());
    if (lines.size() >= 3) p.path = lines[2];
    if (lines.size() >= 4) p.origin = wcstoull(lines[3].c_str(), nullptr, 10);
    return p;
}

void StateStore::SaveProgress(const PlaybackProgress& progress) const {
    if (progress.index < 0 || progress.path.empty()) return;

    wchar_t idxBuf[64], posBuf[64];
    swprintf(idxBuf, 64, L"%d\n", progress.index);
    swprintf(posBuf, 64, L"%.3f\n", progress.position);
    std::wstring text = std::wstring(idxBuf) + posBuf + progress.path + L"\n";
    text += std::to_wstring(progress.origin) + L"\n";
    WriteTextUtf8(File(L"lastsong"), text);
}

std::optional<std::wstring> StateStore::LoadLastFolder() const {
    std::vector<std::wstring> lines = ReadLinesAuto(File(L"lastfolder"));
    if (lines.empty()) return std::nullopt;
    return lines[0];
}

void StateStore::SaveLastFolder(const std::wstring& folder) const {
    if (folder.empty()) return;
    WriteTextUtf8(File(L"lastfolder"), folder + L"\n");
}

int StateStore::LoadVolume(int fallback) const {
    std::wstring text = ReadTextAuto(File(L"volume"));
    if (text.empty()) return fallback;
    int vol = _wtoi(text.c_str());
    if (vol < 0 || vol > 100) return fallback;
    return vol;
}

void StateStore::SaveVolume(int volume) const {
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    wchar_t buf[16];
    swprintf(buf, 16, L"%d\n", volume);
    WriteTextUtf8(File(L"volume"), buf);
}
