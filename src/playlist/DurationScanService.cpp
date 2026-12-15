// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "DurationScanService.h"
#include "DurationCache.h"
#include "PlaylistManager.h"

#include <utility>
#include <windows.h>

DurationScanService::DurationScanService(PlaylistManager& playlist,
                                         DurationCache& cache,
                                         ProbeFn probe)
    : m_playlist(playlist), m_cache(cache), m_probe(std::move(probe)) {}

void DurationScanService::ApplyCache() {
    for (int i = 0; i < m_playlist.GetCount(); i++) {
        auto& song = m_playlist.GetSongs()[i];
        if (song.duration > 0) continue;
        double cached = m_cache.Get(song.filePath);
        if (cached > 0) song.duration = cached;
    }
}

bool DurationScanService::EnqueueMissing() {
    m_pending.clear();
    for (int i = 0; i < m_playlist.GetCount(); i++) {
        if (m_fullScan || m_playlist.GetSong(i).duration <= 0)
            m_pending.push_back(i);
    }
    if (m_pending.empty()) m_fullScan = false;
    return !m_pending.empty();
}

bool DurationScanService::StartFullRescan() {
    if (m_fullScan) return false;
    m_pending.clear();
    for (int i = 0; i < m_playlist.GetCount(); i++)
        m_pending.push_back(i);
    if (m_pending.empty()) return false;
    m_fullScan = true;
    return true;
}

bool DurationScanService::Step() {
    if (m_pending.empty()) {
        m_fullScan = false;
        return false;
    }

    int idx = m_pending.back();
    m_pending.pop_back();

    if (idx < 0 || idx >= m_playlist.GetCount()) {
        if (m_pending.empty()) m_fullScan = false;
        return !m_pending.empty();
    }

    auto& song = m_playlist.GetSongs()[idx];
    bool needProbe = true;

    if (m_fullScan) {
        // 文件未变且缓存已有有效时长 → 跳过, 不重复探测
        double cached = m_cache.Get(song.filePath);
        if (cached > 0) {
            needProbe = false;
            if (song.duration <= 0) {
                song.duration = cached;
                if (m_listener) m_listener->OnDurationUpdated(idx);
            }
        }
    } else if (song.duration > 0) {
        needProbe = false;
    }

    if (needProbe) {
        double dur = m_probe ? m_probe(song.filePath) : 0.0;
        bool missing = dur<=0 && GetFileAttributesW(song.filePath.c_str())==INVALID_FILE_ATTRIBUTES;
        if (song.missing != missing) {
            song.missing = missing;
            if (m_listener) m_listener->OnDurationUpdated(idx);
        }
        if (dur > 0) {
            song.duration = dur;
            m_cache.Put(song.filePath, dur);
            if (m_listener) m_listener->OnDurationUpdated(idx);
        }
    }

    if (m_pending.empty()) m_fullScan = false;
    return !m_pending.empty();
}
