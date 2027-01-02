// SPDX-License-Identifier: GPL-3.0-only
#include "PlaybackController.h"
#include "AudioEngine.h"
#include <set>

#include <algorithm>

std::wstring PlaybackController::CurrentPath() const {
    if (!m_interlude.empty()) return m_interlude;
    return m_currentIndex >= 0 && m_currentIndex < Count() ? m_paths[m_currentIndex] : L"";
}

void PlaybackController::SetQueue(PlaylistId origin, SongPaths paths) {
    m_origin = origin;
    m_paths = std::move(paths);
    ++m_generation;
    m_currentIndex = m_nextScheduled = -1;
    m_stopReservation = false;
    m_insert.clear();
    m_interlude.clear();
    ClearHistory();
    if (m_mode == PlayMode::Shuffle) m_rounds.Sync(origin, m_paths);
}

bool PlaybackController::PlayQueue(PlaylistId origin, SongPaths paths, int index) {
    if (index < 0 || index >= (int)paths.size()) return false;
    if (origin == m_origin && paths == m_paths) return PlayFromList(index);
    if (!m_audio.Load(paths[index])) {
        if (m_listener) m_listener->OnPlaybackFailed(-1, paths[index] + L" · " + m_audio.GetErrorMessage());
        return false;
    }
    SetQueue(origin, std::move(paths));
    Started(index);
    return true;
}

void PlaybackController::Started(int index, bool autoplay) {
    if (m_listener) m_listener->OnPlaybackLoadStarted(index);
    m_currentIndex = index;
    if (m_mode == PlayMode::Shuffle && m_interlude.empty() && index >= 0)
        m_rounds.Visit(m_origin, m_paths[index]);
    if (m_stopReservation && SamePath(CurrentPath(), ScheduledPath())) ClearStopReservation();
    if (m_listener) m_listener->OnSongLoaded(index);
    if (m_audio.IsBalanceEnabled()) m_audio.ApplyBalance();
    if (autoplay) {
        m_audio.Play();
        if (m_listener) m_listener->OnPlaybackStarted(index);
    } else if (m_listener) m_listener->OnPlaybackRestored(index, false);
}

void PlaybackController::SchedulePath(const std::wstring& path) {
    SetReservation(path, false);
}

bool PlaybackController::TryScheduleStop(const std::wstring& path, bool replace) {
    const auto current = CurrentPath();
    if (m_mode == PlayMode::Sequential || current.empty() || SamePath(path, current) || path.empty()) {
        ClearStopReservation();
        return true;
    }
    const auto next = ScheduledPath();
    if (SamePath(next, path)) return true; // Preserve manual ownership.
    if (!next.empty() && !replace) return false;
    SetReservation(path, true);
    return true;
}

void PlaybackController::ClearStopReservation() {
    if (m_stopReservation) SetReservation(L"", false);
}

void PlaybackController::SetReservation(const std::wstring& path, bool automatic) {
    m_stopReservation = automatic && !path.empty();
    m_insert.clear();
    m_nextScheduled = IndexOfPath(path);
    if (m_nextScheduled < 0) m_insert = path;
}

std::wstring PlaybackController::ScheduledPath() const {
    return m_nextScheduled >= 0 && m_nextScheduled < Count() ? m_paths[m_nextScheduled] : m_insert;
}

bool PlaybackController::PlayScheduled(bool autoplay) {
    auto path = ScheduledPath();
    int target = m_nextScheduled;
    m_stopReservation = false;
    m_nextScheduled = -1;
    m_insert.clear();
    if (path.empty() || !m_audio.Load(path)) return false;
    if (target >= 0) {
        m_interlude.clear();
        RecordHistory(target);
        Started(target, autoplay);
    } else {
        // 插播仅覆盖当前显示路径，队列游标留在原曲。
        m_interlude = path;
        Started(m_currentIndex, autoplay);
    }
    return true;
}

void PlaybackController::RestoreQueueOrder(SongPaths paths) {
    auto current = m_currentIndex < 0 || m_currentIndex >= Count() ? L"" : m_paths[m_currentIndex];
    auto scheduled = ScheduledPath();
    m_paths = std::move(paths);
    m_currentIndex = IndexOfPath(current);
    SetReservation(scheduled, m_stopReservation);
    if (m_mode == PlayMode::Shuffle) m_rounds.Sync(m_origin, m_paths);
}

void PlaybackController::RemovePaths(const SongPaths& removed) {
    std::set<std::wstring, PathLess> gone(removed.begin(), removed.end());
    auto path = CurrentPath();
    auto scheduled = ScheduledPath();
    bool anchorRemoved = m_currentIndex >= 0 && m_currentIndex < Count() && gone.contains(m_paths[m_currentIndex]);
    int next = 0;
    for (int i = 0; i < m_currentIndex && i < Count(); ++i) if (!gone.contains(m_paths[i])) ++next;
    auto drop = [&](const auto& p) { return gone.contains(p); };
    std::erase_if(m_playHistory, drop);
    std::erase_if(m_forwardHistory, drop);
    std::erase_if(m_paths, drop);
    SetReservation(gone.contains(scheduled) ? L"" : scheduled, m_stopReservation);
    if (!gone.contains(path)) {
        if (m_currentIndex >= 0) m_currentIndex = m_interlude.empty() ? IndexOfPath(path) : next - int(anchorRemoved);
        if (m_mode == PlayMode::Shuffle) m_rounds.Sync(m_origin, m_paths);
        return;
    }
    bool autoplay = m_audio.IsPlaying() && !m_audio.IsFading();
    m_interlude.clear();
    m_currentIndex = -1;
    if (m_mode == PlayMode::Shuffle) m_rounds.Sync(m_origin, m_paths);
    if (PlayScheduled(autoplay)) return;
    if (m_mode == PlayMode::Shuffle) {
        if (PlayShuffled(autoplay)) return;
        next = Count();
    }
    for (; next < Count(); ++next) {
        if (m_audio.Load(m_paths[next])) {
            Started(next, autoplay);
            return;
        }
    }
    m_audio.Unload();
    if (m_listener) m_listener->OnPlaybackStopped();
}

bool PlaybackController::IsLoaded() const { return m_audio.IsLoaded(); }
double PlaybackController::Position() const { return m_audio.GetPosition(); }
double PlaybackController::Length() const { return m_audio.GetLength(); }

int PlaybackController::IndexOfPath(const std::wstring& path) const {
    for (int i = 0; i < Count(); i++) {
        if (SamePath(m_paths[i], path)) return i;
    }
    return -1;
}

void PlaybackController::PushPlayHistory(const std::wstring& path) {
    constexpr size_t kMaxHistory = 200;
    m_playHistory.push_back(path);
    if (m_playHistory.size() > kMaxHistory)
        m_playHistory.erase(m_playHistory.begin());
}

// 一次"前进式"换歌(下一首/自动续播/手动选歌)时记一笔:
// 当前歌入后退栈, 并清空前进栈(相当于浏览器里跳到了新页面, 旧的前进路径作废)
void PlaybackController::RecordHistory(int newIndex) {
    if (m_currentIndex >= 0 && m_currentIndex < Count() &&
        m_currentIndex != newIndex) {
        PushPlayHistory(m_paths[m_currentIndex]);
    }
    m_forwardHistory.clear();
}

void PlaybackController::ClearHistory() {
    m_playHistory.clear();
    m_forwardHistory.clear();
}

void PlaybackController::Reshuffle() {
    m_rounds.Restart(m_origin, m_paths, CurrentPath());
    if (m_interlude.empty() && m_currentIndex >= 0) m_rounds.Visit(m_origin, CurrentPath());
    m_forwardHistory.clear();
}

void PlaybackController::StartQueue(PlaylistId origin, SongPaths paths) {
    if (paths.empty()) return;
    if (m_mode != PlayMode::Shuffle) {
        PlayQueue(origin, std::move(paths), 0);
        return;
    }
    m_rounds.Sync(origin, paths);
    for (size_t n = 0; n < paths.size(); ++n) {
        auto path = m_rounds.Next(origin, paths, origin == m_origin ? CurrentPath() : L"");
        auto it = std::find_if(paths.begin(), paths.end(), [&](const auto& p){ return SamePath(path,p); });
        if (it == paths.end()) return;
        int index = static_cast<int>(it - paths.begin());
        if (m_audio.Load(*it)) {
            if (origin != m_origin || paths != m_paths) SetQueue(origin, std::move(paths));
            else RecordHistory(index);
            m_interlude.clear();
            Started(index);
            return;
        }
        m_rounds.Visit(origin, path);
    }
    if (m_listener) m_listener->OnPlaybackFailed(-1, m_audio.GetErrorMessage());
}

bool PlaybackController::PlayShuffled(bool autoplay) {
    for (int n = 0; n < Count(); ++n) {
        auto path = m_rounds.Next(m_origin, m_paths, CurrentPath());
        int index = IndexOfPath(path);
        if (index < 0) return false;
        if (m_audio.Load(m_paths[index])) {
            m_interlude.clear();
            RecordHistory(index);
            Started(index, autoplay);
            return true;
        }
        // Skip an unreadable entry for this round, without blocking subsequent songs.
        m_rounds.Visit(m_origin, path);
    }
    return false;
}

bool PlaybackController::PlayAt(int index, bool recordHistory) {
    if (index < 0 || index >= Count()) return false;

    if (!m_audio.Load(m_paths[index])) {
        if (m_listener) m_listener->OnPlaybackFailed(index, m_audio.GetErrorMessage());
        return false;
    }
    m_interlude.clear();
    if (recordHistory) RecordHistory(index);
    Started(index);
    return true;
}

bool PlaybackController::PlayFromList(int index) {
    if (index < 0 || index >= Count()) return false;
    return PlayAt(index);
}

bool PlaybackController::Restore(int index, double position, bool autoplay) {
    if (index < 0 || index >= Count()) return false;
    if (!m_audio.Load(m_paths[index])) return false;

    m_currentIndex = index;
    if (m_mode == PlayMode::Shuffle) m_rounds.Visit(m_origin, m_paths[index]);
    if (position > 0) m_audio.SetPosition(position);

    if (m_listener) m_listener->OnSongLoaded(index);
    if (m_audio.IsBalanceEnabled()) m_audio.ApplyBalance();
    if (autoplay) m_audio.Play();
    if (m_listener) m_listener->OnPlaybackRestored(index, autoplay);
    return true;
}

void PlaybackController::TogglePause() {
    if (!m_audio.IsLoaded()) return;
    if (m_audio.IsPlaying() && !m_audio.IsFading()) {
        m_audio.PauseFade(500);
    } else {
        m_audio.PlayFade();
    }
    if (m_listener) m_listener->OnPlaybackStateChanged();
}

void PlaybackController::Restart() {
    if (!m_audio.IsLoaded()) return;
    m_audio.SetPosition(0);
    if (!m_audio.IsPlaying() || m_audio.IsFading()) {
        m_audio.PlayFade();
        if (m_listener) m_listener->OnPlaybackStateChanged();
    }
}

void PlaybackController::Next() {
    int count = Count();
    if (count == 0) return;

    // 回退过之后再点下一首, 先沿前进栈返回(浏览器式)
    while (!m_forwardHistory.empty()) {
        std::wstring path = m_forwardHistory.back();
        m_forwardHistory.pop_back();
        int idx = IndexOfPath(path);
        if (idx < 0 || idx == m_currentIndex) continue;
        if (m_currentIndex >= 0 && m_currentIndex < count)
            PushPlayHistory(m_paths[m_currentIndex]);
        PlayAt(idx, false);
        return;
    }

    if (PlayScheduled()) return;
    if (m_mode == PlayMode::Shuffle) PlayShuffled();
    else PlayAt((m_currentIndex + 1) % count);
}

void PlaybackController::Prev() {
    int count = Count();
    if (count == 0) return;

    // 后退: 回到"刚才播放过的那首", 而不是歌单里的前一格
    while (!m_playHistory.empty()) {
        std::wstring path = m_playHistory.back();
        m_playHistory.pop_back();
        int idx = IndexOfPath(path);
        if (idx < 0 || idx == m_currentIndex) continue;
        if (m_currentIndex >= 0 && m_currentIndex < count)
            m_forwardHistory.push_back(m_paths[m_currentIndex]);
        PlayAt(idx, false);
        return;
    }

    // 没有历史可回退(如刚启动): 回到歌单前一首/末尾
    int idx = (m_currentIndex <= 0) ? count - 1 : m_currentIndex - 1;
    PlayAt(idx);
}

void PlaybackController::HandleSongEnded(bool stopAfterTrack) {
    if (m_listener) m_listener->OnPlaybackEnded();
    if (stopAfterTrack && m_audio.IsLoaded()) {
        m_audio.Pause();
        m_audio.SetPosition(0);
        if (m_listener) {
            m_listener->OnPlaybackStateChanged();
            m_listener->OnFadeCompleted();
        }
        return;
    }
    m_audio.NotifyEndOfSong();

    // Leave any scheduled track intact. A sleep stop takes priority over all modes.
    int count = Count();
    if (stopAfterTrack || count == 0) {
        m_currentIndex=-1;
        m_interlude.clear();
        if (m_listener) m_listener->OnPlaybackStopped();
        return;
    }

    if (PlayScheduled()) return;
    int next = m_currentIndex + 1;
    if (m_mode == PlayMode::RepeatOne && m_interlude.empty()) next = m_currentIndex;
    if (m_mode == PlayMode::Shuffle) {
        if (PlayShuffled()) return;
        next = count;
    }
    m_interlude.clear();
    for (int tries = 0; tries < count && next >= 0 && next < count; ++tries) {
        if (m_audio.Load(m_paths[next])) {
            RecordHistory(next);
            Started(next);
            return;
        }
        ++next;
    }
    m_currentIndex = -1;
    if (m_listener) m_listener->OnPlaybackStopped();
}

void PlaybackController::HandleFadeComplete() {
    // 淡出可能已被 PlayFade() 取消; 此时不能把宿主切到"已暂停"
    if (!m_audio.IsFading()) return;
    m_audio.OnFadeComplete();
    if (m_listener) m_listener->OnFadeCompleted();
}

void PlaybackController::SetMode(PlayMode mode) {
    if (m_mode == mode) return;
    m_mode = mode;
    if (m_mode == PlayMode::Shuffle && !m_paths.empty()) {
        m_rounds.Sync(m_origin, m_paths);
        m_rounds.Visit(m_origin, CurrentPath());
    }
}

void PlaybackController::CycleMode() {
    switch (m_mode) {
        case PlayMode::Sequential: SetMode(PlayMode::RepeatOne); break;
        case PlayMode::RepeatOne:  SetMode(PlayMode::Shuffle); break;
        case PlayMode::Shuffle:    SetMode(PlayMode::Sequential); break;
    }
}

void PlaybackController::Reset() {
    m_audio.Unload();
    SetQueue(LibraryId, {});
}
