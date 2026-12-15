// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include "PlaylistManager.h"
#include "PlaybackController.h"
#include <map>
#include <set>

// 输入下标必须先从显示行转换到来源下标。写入成功后才能改变列表和队列。
class PlaylistActions {
public:
    using Songs = std::vector<SongInfo>;
    using Save = std::function<bool(const Songs&)>;

    bool CanUndo(PlaylistId source) const { return source == m_source && !m_removed.empty(); }
    void Clear() { *this = PlaylistActions{}; }

    bool Remove(PlaylistId source, Songs& songs, PlaybackController& queue,
                const std::set<int>& selected, const Save& save) {
        if (selected.empty() || *selected.begin()<0 || *selected.rbegin()>=(int)songs.size())
            return false;
        Songs kept;
        kept.reserve(songs.size()-selected.size());
        std::map<int, SongInfo> removed;
        SongPaths paths;
        for (int i=0; i<(int)songs.size(); ++i) {
            if (selected.contains(i)) {
                removed.emplace(i,songs[i]);
                paths.push_back(songs[i].filePath);
            } else kept.push_back(songs[i]);
        }
        if (!save(kept)) return false;
        songs.swap(kept);
        m_source = source;
        m_removed.swap(removed);
        m_generation = queue.Generation();
        m_previous = source == queue.Origin() ? queue.Paths() : SongPaths{};
        if (source == queue.Origin()) queue.RemovePaths(paths);
        return true;
    }

    bool Undo(PlaylistId source, Songs& songs, PlaybackController& queue,
              const Save& save, std::vector<int>& indices) {
        if (!CanUndo(source)) return false;
        Songs restored;
        restored.reserve(songs.size()+m_removed.size());
        std::set<std::wstring, PathLess> seen;
        for (auto& song:songs) seen.insert(song.filePath);
        auto it = songs.begin();
        std::vector<int> result;
        for (auto& [index,song] : m_removed) {
            if (!seen.insert(song.filePath).second) continue;
            while (it!=songs.end() && (int)restored.size()<index) restored.push_back(*it++);
            result.push_back((int)restored.size());
            restored.push_back(song);
        }
        restored.insert(restored.end(),it,songs.end());
        if (!save(restored)) return false;
        songs.swap(restored);
        indices.swap(result);
        if (m_generation==queue.Generation() && !m_previous.empty())
            queue.RestoreQueueOrder(std::move(m_previous));
        Clear();
        return true;
    }
private:
    PlaylistId m_source = LibraryId;
    std::map<int, SongInfo> m_removed;
    unsigned m_generation = 0;
    SongPaths m_previous;
};
