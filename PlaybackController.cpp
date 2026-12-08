// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "PlaybackController.h"
#include "AudioEngine.h"
#include "PlaylistManager.h"

#include <algorithm>
#include <cstdlib>

PlaybackController::PlaybackController(AudioEngine& audio, PlaylistManager& playlist)
    : m_audio(audio), m_playlist(playlist) {}

bool PlaybackController::IsLoaded() const { return m_audio.IsLoaded(); }
double PlaybackController::Position() const { return m_audio.GetPosition(); }
double PlaybackController::Length() const { return m_audio.GetLength(); }

int PlaybackController::IndexOfPath(const std::wstring& path) const {
    for (int i = 0; i < m_playlist.GetCount(); i++) {
        if (m_playlist.GetFile(i) == path) return i;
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
    if (m_currentIndex >= 0 && m_currentIndex < m_playlist.GetCount() &&
        m_currentIndex != newIndex) {
        PushPlayHistory(m_playlist.GetFile(m_currentIndex));
    }
    m_forwardHistory.clear();
}

void PlaybackController::ClearHistory() {
    m_playHistory.clear();
    m_forwardHistory.clear();
}

void PlaybackController::Reshuffle() {
    int count = m_playlist.GetCount();
    if (count == 0) return;
    m_shuffleOrder.resize(count);
    for (int i = 0; i < count; i++) m_shuffleOrder[i] = i;
    for (int i = count - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        std::swap(m_shuffleOrder[i], m_shuffleOrder[j]);
    }
    m_shufflePos = 0;
}

// 把 index 从随机序列原位置摘出来、插到当前歌之后, 游标随之指向它。
// 目的: 手动选歌后随机序列依然连续(不跳歌、不重复)
void PlaybackController::MoveNextInShuffle(int index) {
    if (m_shuffleOrder.size() != (size_t)m_playlist.GetCount())
        Reshuffle();

    int anchor = -1;
    if (m_currentIndex >= 0) {
        for (size_t i = 0; i < m_shuffleOrder.size(); i++) {
            if (m_shuffleOrder[i] == m_currentIndex) { anchor = (int)i; break; }
        }
    }

    auto it = std::find(m_shuffleOrder.begin(), m_shuffleOrder.end(), index);
    if (it == m_shuffleOrder.end()) return;
    m_shuffleOrder.erase(it);

    int insertAt = anchor + 1;
    if (insertAt > (int)m_shuffleOrder.size()) insertAt = (int)m_shuffleOrder.size();
    if (insertAt < 0) insertAt = 0;
    m_shuffleOrder.insert(m_shuffleOrder.begin() + insertAt, index);
    m_shufflePos = insertAt;
}

bool PlaybackController::PlayAt(int index, bool recordHistory) {
    if (index < 0 || index >= m_playlist.GetCount()) return false;

    if (m_listener) m_listener->OnPlaybackLoadStarted(index);

    const std::wstring& path = m_playlist.GetFile(index);
    if (!m_audio.Load(path)) {
        if (m_listener) m_listener->OnPlaybackFailed(index, m_audio.GetErrorMessage());
        return false;
    }

    if (recordHistory) RecordHistory(index);
    m_currentIndex = index;

    if (m_listener) m_listener->OnSongLoaded(index);
    if (m_audio.IsBalanceEnabled()) m_audio.ApplyBalance();

    m_audio.Play();
    if (m_listener) m_listener->OnPlaybackStarted(index);
    return true;
}

bool PlaybackController::PlayFromList(int index) {
    if (index < 0 || index >= m_playlist.GetCount()) return false;
    if (m_mode == PlayMode::Shuffle && index != m_currentIndex)
        MoveNextInShuffle(index);
    return PlayAt(index);
}

bool PlaybackController::Restore(int index, double position, bool autoplay) {
    if (index < 0 || index >= m_playlist.GetCount()) return false;
    if (!m_audio.Load(m_playlist.GetFile(index))) return false;

    m_currentIndex = index;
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
    int count = m_playlist.GetCount();
    if (count == 0) return;

    // 回退过之后再点下一首, 先沿前进栈返回(浏览器式)
    while (!m_forwardHistory.empty()) {
        std::wstring path = m_forwardHistory.back();
        m_forwardHistory.pop_back();
        int idx = IndexOfPath(path);
        if (idx < 0 || idx == m_currentIndex) continue;
        if (m_currentIndex >= 0 && m_currentIndex < count)
            PushPlayHistory(m_playlist.GetFile(m_currentIndex));
        PlayAt(idx, false);
        return;
    }

    int idx;
    if (m_mode == PlayMode::Shuffle) {
        m_shufflePos++;
        if (m_shufflePos >= (int)m_shuffleOrder.size()) Reshuffle();
        idx = m_shuffleOrder[m_shufflePos];
    } else {
        idx = (m_currentIndex + 1) % count;
    }
    PlayAt(idx);
}

void PlaybackController::Prev() {
    int count = m_playlist.GetCount();
    if (count == 0) return;

    // 后退: 回到"刚才播放过的那首", 而不是歌单里的前一格
    while (!m_playHistory.empty()) {
        std::wstring path = m_playHistory.back();
        m_playHistory.pop_back();
        int idx = IndexOfPath(path);
        if (idx < 0 || idx == m_currentIndex) continue;
        if (m_currentIndex >= 0 && m_currentIndex < count)
            m_forwardHistory.push_back(m_playlist.GetFile(m_currentIndex));
        PlayAt(idx, false);
        return;
    }

    // 没有历史可回退(如刚启动): 回到歌单前一首/末尾
    int idx = (m_currentIndex <= 0) ? count - 1 : m_currentIndex - 1;
    PlayAt(idx);
}

void PlaybackController::HandleSongEnded() {
    if (m_listener) m_listener->OnPlaybackEnded();
    m_audio.NotifyEndOfSong();

    int count = m_playlist.GetCount();
    if (count == 0) return;

    int next = -1;
    switch (m_mode) {
        case PlayMode::RepeatOne:
            next = m_currentIndex;
            break;
        case PlayMode::Shuffle:
            m_shufflePos++;
            if (m_shufflePos >= (int)m_shuffleOrder.size())
                Reshuffle();
            if (!m_shuffleOrder.empty())
                next = m_shuffleOrder[m_shufflePos];
            break;
        case PlayMode::Sequential:
        default:
            if (m_currentIndex + 1 < count)
                next = m_currentIndex + 1;
            break;
    }

    if (m_nextScheduled >= 0 && m_nextScheduled < count) {
        next = m_nextScheduled;
        m_nextScheduled = -1;
    }

    if (next >= 0 && next < count) {
        PlayAt(next);
    } else {
        m_currentIndex = -1;
        if (m_listener) m_listener->OnPlaybackStopped();
    }
}

void PlaybackController::HandleFadeComplete() {
    // 淡出可能已被 PlayFade() 取消; 此时不能把宿主切到"已暂停"
    if (!m_audio.IsFading()) return;
    m_audio.OnFadeComplete();
    if (m_listener) m_listener->OnFadeCompleted();
}

void PlaybackController::SetMode(PlayMode mode) {
    m_mode = mode;
    if (m_mode == PlayMode::Shuffle) Reshuffle();
}

void PlaybackController::CycleMode() {
    PlayMode old = m_mode;
    switch (m_mode) {
        case PlayMode::Sequential: m_mode = PlayMode::RepeatOne; break;
        case PlayMode::RepeatOne:  m_mode = PlayMode::Shuffle;    break;
        case PlayMode::Shuffle:    m_mode = PlayMode::Sequential; break;
    }
    if (m_mode == PlayMode::Shuffle && old != PlayMode::Shuffle) Reshuffle();
}

void PlaybackController::Reset() {
    m_audio.Unload();
    m_currentIndex = -1;
    m_nextScheduled = -1;
    ClearHistory();
}

void PlaybackController::ScheduleNext(int index) {
    m_nextScheduled = index;
}

bool PlaybackController::OnSongRemoved(int index) {
    if (m_nextScheduled == index)
        m_nextScheduled = -1;
    else if (m_nextScheduled > index)
        m_nextScheduled--;

    bool removedCurrent = false;
    if (m_currentIndex == index) {
        m_audio.Unload();
        m_currentIndex = -1;
        removedCurrent = true;
    } else if (m_currentIndex > index) {
        m_currentIndex--;
    }

    if (m_mode == PlayMode::Shuffle || !m_shuffleOrder.empty())
        Reshuffle();
    return removedCurrent;
}

void PlaybackController::OnSongInserted(int index) {
    if (m_currentIndex >= index) m_currentIndex++;
    if (m_nextScheduled >= index) m_nextScheduled++;
    if (m_mode == PlayMode::Shuffle || !m_shuffleOrder.empty())
        Reshuffle();
}

void PlaybackController::RemapCurrentIndex(const std::wstring& currentPath) {
    m_currentIndex = currentPath.empty() ? -1 : IndexOfPath(currentPath);
}

void PlaybackController::OnPlaylistReordered(const std::wstring& currentPath) {
    RemapCurrentIndex(currentPath);
    if (m_mode == PlayMode::Shuffle) Reshuffle();
}

void PlaybackController::EnsureShuffleValid() {
    if (m_shuffleOrder.size() != (size_t)m_playlist.GetCount())
        Reshuffle();
}
