// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "PlaylistManager.h"
#include "MetadataParser.h"
#include "TextFile.h"
#include <windows.h>
#include <cstring>
#include <algorithm>

PlaylistManager::PlaylistManager() {}

bool PlaylistManager::IsAudioExtension(const std::wstring& ext) {
    std::wstring lower = ext;
    for (auto& c : lower) c = towlower(c);
    return (lower == L".mp3" || lower == L".flac" || lower == L".wav");
}

void PlaylistManager::ScanFolder(const std::wstring& folderPath) {
    m_songs.clear();
    ScanDirectory(folderPath);
    Sort(1, true);
}

void PlaylistManager::ScanDirectory(const std::wstring& dirPath) {
    std::wstring searchPath = dirPath + L"\\*";
    WIN32_FIND_DATAW findData;
    HANDLE hFind = FindFirstFileExW(searchPath.c_str(), FindExInfoBasic,
                                     &findData, FindExSearchNameMatch, NULL, 0);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do {
        if (wcscmp(findData.cFileName, L".") == 0 ||
            wcscmp(findData.cFileName, L"..") == 0)
            continue;

        std::wstring fullPath = dirPath + L"\\" + findData.cFileName;

        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ScanDirectory(fullPath);
        } else {
            const wchar_t* dot = wcsrchr(findData.cFileName, L'.');
            std::wstring ext = dot ? dot : L"";
            if (IsAudioExtension(ext)) {
                SongInfo info;
                info.filePath = fullPath;
                info.duration = 0;
                ReadFileTags(fullPath, info);
                m_songs.push_back(info);
            }
        }
    } while (FindNextFileW(hFind, &findData));
    FindClose(hFind);
}

void PlaylistManager::ReadFileTags(const std::wstring& filePath, SongInfo& info) {
    MetadataParser::TrackTags tags;
    MetadataParser::ParseFileTags(filePath, tags);
    if (!tags.title.empty())  info.title  = Utf8OrAnsiToWide(tags.title);
    if (!tags.artist.empty()) info.artist = Utf8OrAnsiToWide(tags.artist);
    if (!tags.album.empty())  info.album  = Utf8OrAnsiToWide(tags.album);
    if (info.title.empty()) info.title = GetDisplayNameFromPath(filePath);
}

std::wstring PlaylistManager::GetDisplayNameFromPath(const std::wstring& path) {
    size_t pos = path.rfind(L'\\');
    if (pos == std::wstring::npos) pos = path.rfind(L'/');
    std::wstring file = (pos == std::wstring::npos) ? path : path.substr(pos + 1);
    size_t dot = file.rfind(L'.');
    if (dot != std::wstring::npos) {
        std::wstring ext = file.substr(dot);
        for (auto& c : ext) c = towlower(c);
        if (ext == L".mp3" || ext == L".flac" || ext == L".wav")
            file = file.substr(0, dot);
    }
    return file;
}

void PlaylistManager::AddFile(const std::wstring& filePath) {
    SongInfo info;
    info.filePath = filePath;
    info.duration = 0;
    ReadFileTags(filePath, info);
    m_songs.push_back(info);
}

void PlaylistManager::Clear() {
    m_songs.clear();
}

void PlaylistManager::RemoveAt(int index) {
    if (index >= 0 && index < (int)m_songs.size())
        m_songs.erase(m_songs.begin() + index);
}

void PlaylistManager::InsertAt(int index, const SongInfo& song) {
    if (index < 0) index = 0;
    if (index > (int)m_songs.size()) index = (int)m_songs.size();
    m_songs.insert(m_songs.begin() + index, song);
}

const std::wstring& PlaylistManager::GetFile(int index) const {
    static const std::wstring empty;
    if (index < 0 || index >= (int)m_songs.size()) return empty;
    return m_songs[index].filePath;
}

const SongInfo& PlaylistManager::GetSong(int index) const {
    static const SongInfo empty{};
    if (index < 0 || index >= (int)m_songs.size()) return empty;
    return m_songs[index];
}

void PlaylistManager::UpdateMetadata(int index, const std::wstring& artist,
                                     const std::wstring& title,
                                     const std::wstring& album,
                                     double duration) {
    if (index < 0 || index >= (int)m_songs.size()) return;
    m_songs[index].missing = false;
    if (!title.empty())  m_songs[index].title    = title;
    if (!artist.empty()) m_songs[index].artist   = artist;
    if (!album.empty())  m_songs[index].album    = album;
    if (duration > 0)    m_songs[index].duration = duration;
}

void PlaylistManager::Sort(int column, bool ascending) {
    std::sort(m_songs.begin(), m_songs.end(),
        [column, ascending](const SongInfo& a, const SongInfo& b) {
            int cmp = 0;
            auto cmpStr = [](const std::wstring& x, const std::wstring& y) -> int {
                return CompareStringW(LOCALE_USER_DEFAULT,
                    NORM_LINGUISTIC_CASING | SORT_DIGITSASNUMBERS,
                    x.c_str(), -1, y.c_str(), -1) - 2;
            };
            switch (column) {
                case 1: // 标题
                    cmp = cmpStr(a.title, b.title);
                    if (cmp == 0) cmp = cmpStr(a.artist, b.artist);
                    break;
                case 2: // 专辑
                    cmp = cmpStr(a.album, b.album);
                    if (cmp == 0) cmp = cmpStr(a.title, b.title);
                    break;
                case 3: // 时长
                    if (a.duration < b.duration) cmp = -1;
                    else if (a.duration > b.duration) cmp = 1;
                    else cmp = 0;
                    break;
                default:
                    return false;
            }
            return ascending ? (cmp < 0) : (cmp > 0);
        });
}
