// SPDX-License-Identifier: GPL-3.0-only
#include "PlaylistManager.h"
#include "PlaylistOrder.h"
#include "MetadataParser.h"
#include "AudioFormats.h"
#include "PathUtil.h"
#include "TextFile.h"
#include <windows.h>
#include <cstring>
#include <algorithm>

PlaylistManager::PlaylistManager() {}

bool PlaylistManager::IsAudioExtension(const std::wstring& ext) {
    return AudioFormats::Supports(ext);
}

size_t PlaylistManager::ScanFolder(const std::wstring& folderPath) {
    m_songs.clear();
    const auto errors = VisitFiles(folderPath, [this](const std::wstring& path) {
        const auto dot = path.find_last_of(L'.');
        if (dot != path.npos && AudioFormats::Supports(std::wstring_view(path).substr(dot)))
            AddFile(path);
    });
    Sort(1, true);
    return errors;
}

size_t PlaylistManager::VisitFiles(const std::wstring& folder, const FileVisitor& visit) {
    std::vector<std::wstring> pending{folder};
    size_t errors = 0;
    while (!pending.empty()) {
        auto dir = std::move(pending.back());
        pending.pop_back();
        if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
        WIN32_FIND_DATAW entry{};
        HANDLE search = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic,
                                         &entry, FindExSearchNameMatch, nullptr, 0);
        if (search == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) ++errors;
            continue;
        }
        do {
            if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                visit(dir + entry.cFileName);
            } else if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                       wcscmp(entry.cFileName, L".") && wcscmp(entry.cFileName, L"..")) {
                pending.push_back(dir + entry.cFileName);
            }
        } while (FindNextFileW(search, &entry));
        if (GetLastError() != ERROR_NO_MORE_FILES) ++errors;
        FindClose(search);
    }
    return errors;
}

void PlaylistManager::ReadFileTags(const std::wstring& filePath, SongInfo& info) {
    MetadataParser::TrackTags tags;
    MetadataParser::ParseFileTags(filePath, tags);
    if (!tags.title.empty())  info.title  = Utf8OrAnsiToWide(tags.title);
    if (!tags.artist.empty()) info.artist = Utf8OrAnsiToWide(tags.artist);
    if (!tags.album.empty())  info.album  = Utf8OrAnsiToWide(tags.album);
    if (info.title.empty()) info.title = PathUtil::DisplayName(filePath);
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
    std::stable_sort(m_songs.begin(), m_songs.end(),
        [column, ascending](const SongInfo& a, const SongInfo& b) {
            int cmp = 0;
            auto cmpStr = PlaylistOrder::Compare;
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
