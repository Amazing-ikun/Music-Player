// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "UserPlaylistStore.h"
#include <map>
#include <random>

class PlayHistory;

// Paths survive re-sorting, source changes and restarts. The next track is at the back.
class ShuffleRounds {
public:
    void Load(const std::wstring& file, bool smart, const PlayHistory* history);
    bool Save();
    void Sync(PlaylistId id, const SongPaths& paths);
    void SetSmart(bool smart);
    void Restart(PlaylistId id, const SongPaths& paths, const std::wstring& avoid);
    void Visit(PlaylistId id, const std::wstring& path);
    std::wstring Next(PlaylistId id, const SongPaths& paths, const std::wstring& avoid);
    int Played(PlaylistId id) const;
    void Prune(const PlaylistCatalog& catalog, PlaylistId active);
private:
    struct Round {
        SongPaths played, pending;
    };
    void Mix(SongPaths& paths);
    std::map<PlaylistId, Round> rounds;
    std::mt19937 rng{std::random_device{}()};
    std::wstring file;
    const PlayHistory* history = nullptr;
    bool smart = false, dirty = false;
};
