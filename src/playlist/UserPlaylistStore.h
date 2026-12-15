// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

using PlaylistId = std::uint64_t;
constexpr PlaylistId LibraryId = 0;
using SongPaths = std::vector<std::wstring>;

struct UserPlaylist {
    PlaylistId id;
    std::wstring name;
    SongPaths paths;
    size_t Append(const SongPaths& songs);
};

struct PlaylistFolder {
    PlaylistId id;
    std::wstring name;
    bool expanded = true;
    std::vector<UserPlaylist> playlists;
};

// 文件夹和歌单共享递增 ID；删除不回收，0 永久代表音乐库。
struct PlaylistCatalog {
    std::wstring libraryName = L"音乐库";
    PlaylistId nextId = 2;
    std::vector<PlaylistFolder> folders{{1, L"我的歌单"}};

    PlaylistFolder* Folder(PlaylistId id);
    UserPlaylist* List(PlaylistId id);
    const UserPlaylist* List(PlaylistId id) const;
    PlaylistId CreateFolder(const std::wstring& name);
    PlaylistId CreateList(PlaylistId parent, const std::wstring& name, const SongPaths& songs = {});
    bool Rename(PlaylistId id, const std::wstring& name);
    bool Erase(PlaylistId id);
    bool Move(PlaylistId id, size_t finalIndex);
};

struct PathLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const;
};
bool SamePath(const std::wstring& a, const std::wstring& b);

class UserPlaylistStore {
public:
    explicit UserPlaylistStore(std::wstring file);
    bool Load();
    // 在副本上执行一次完整变更；校验和落盘成功后才发布。
    bool Edit(const std::function<bool(PlaylistCatalog&)>& change);
    const PlaylistCatalog& Data() const { return m_data; }
    const std::wstring& Error() const { return m_error; }
private:
    bool Fail(const wchar_t* message);
    std::wstring m_file, m_error;
    PlaylistCatalog m_data;
    bool m_ready = false;
};
