// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include <vector>

#include "PlayMode.h"
#include "ShuffleRounds.h"
#include "UserPlaylistStore.h"

class AudioEngine;


// 播放编排的宿主回调。控制器不直接操作 UI/托盘/统计, 由宿主在约定时点完成。
class PlaybackListener {
public:
    virtual ~PlaybackListener() = default;

    // 即将加载新歌: 宿主应停止计时、停止进度定时器
    virtual void OnPlaybackLoadStarted(int index) {}
    // 音频已加载、当前下标已更新, 尚未开始播放: 宿主可加载歌词
    virtual void OnSongLoaded(int index) {}
    // 已开始播放: 宿主刷新状态栏/列表/播放次数/时长缓存/托盘等
    virtual void OnPlaybackStarted(int index) {}
    // 暂停/恢复/淡出中的状态变化
    virtual void OnPlaybackStateChanged() {}
    // 暂停淡出完成
    virtual void OnFadeCompleted() {}
    // 收到歌曲结束通知, 尚未决定下一首
    virtual void OnPlaybackEnded() {}
    // 没有下一首, 播放结束
    virtual void OnPlaybackStopped() {}
    // 加载失败
    virtual void OnPlaybackFailed(int index, const std::wstring& error) {}
    // 启动恢复完成
    virtual void OnPlaybackRestored(int index, bool playing) {}
};

// ============================================
// PlaybackController - 播放编排
// ============================================
// 职责: 当前曲目、播放模式、随机序列、前进/后退历史、下一首预约、
//       "播完选下一首"的决策, 以及驱动 AudioEngine 执行加载/播放。
// 不负责: UI、托盘、歌词、播放计数、听歌统计、持久化。
// ============================================
class PlaybackController {
public:
    explicit PlaybackController(AudioEngine& audio) : m_audio(audio) {}
    void SetQueue(PlaylistId origin, SongPaths paths);
    bool PlayQueue(PlaylistId origin, SongPaths paths, int index);
    PlaylistId Origin() const { return m_origin; }
    const SongPaths& Paths() const { return m_paths; }
    int Count() const { return (int)m_paths.size(); }
    std::wstring CurrentPath() const;
    void SchedulePath(const std::wstring& path);
    std::wstring ScheduledPath() const;
    // False leaves the queue unchanged until the user confirms the conflicting reservation.
    bool TryScheduleStop(const std::wstring& path, bool replace = false);
    void ClearStopReservation();
    void RemovePaths(const SongPaths& removed);
    void RestoreQueueOrder(SongPaths paths);
    unsigned Generation() const { return m_generation; }

    void SetListener(PlaybackListener* listener) { m_listener = listener; }

    // ---- 播放动作 ----
    bool PlayAt(int index, bool recordHistory = true);
    bool PlayFromList(int index);                 // 随机模式下先调整随机序列
    bool Restore(int index, double position, bool autoplay);
    void TogglePause();
    void Restart();
    void Next();
    void Prev();
    void HandleSongEnded(bool stopAfterTrack = false);
    void HandleFadeComplete();

    // ---- 播放模式 ----
    void SetMode(PlayMode mode);
    PlayMode Mode() const { return m_mode; }
    void CycleMode();
    ShuffleRounds& Rounds() { return m_rounds; }
    int ShufflePlayed() const { return m_rounds.Played(m_origin); }
    void Reshuffle();
    void StartQueue(PlaylistId origin, SongPaths paths);

    void Reset();
    void ClearHistory();

    // ---- 查询 ----
    int CurrentIndex() const { return m_currentIndex; }
    int NextScheduled() const { return m_nextScheduled; }
    bool IsLoaded() const;
    double Position() const;
    double Length() const;

private:
    int IndexOfPath(const std::wstring& path) const;
    bool PlayShuffled(bool autoplay = true);
    void PushPlayHistory(const std::wstring& path);
    void RecordHistory(int newIndex);

    AudioEngine& m_audio;
    SongPaths m_paths;
    PlaylistId m_origin = LibraryId;
    unsigned m_generation = 0;
    std::wstring m_insert, m_interlude;
    bool PlayScheduled(bool autoplay = true);
    void Started(int index, bool autoplay = true);
    PlaybackListener* m_listener = nullptr;

    int m_currentIndex = -1;
    PlayMode m_mode = PlayMode::Sequential;

    ShuffleRounds m_rounds;

    // 浏览器式前进/后退: 存路径, 歌单重排/删歌后依然有效
    std::vector<std::wstring> m_playHistory;
    std::vector<std::wstring> m_forwardHistory;
    int m_nextScheduled = -1;
    bool m_stopReservation = false;
    void SetReservation(const std::wstring& path, bool automatic);
};
