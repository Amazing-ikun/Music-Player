// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

class PlaylistManager;
class DurationCache;

class DurationScanListener {
public:
    virtual ~DurationScanListener() = default;
    // 某一首歌的时长被更新 (需要刷新对应列表行)
    virtual void OnDurationUpdated(int playlistIndex) {}
};

// ============================================
// 歌曲时长扫描
// ============================================
// 职责: 维护待扫描队列、全量重扫标志、逐首探测与缓存写入。
// 不直接操作定时器/HWND: 宿主在 Step() 返回 true 时继续调度。
class DurationScanService {
public:
    using ProbeFn = std::function<double(const std::wstring&)>;

    DurationScanService(PlaylistManager& playlist, DurationCache& cache, ProbeFn probe);

    void SetListener(DurationScanListener* listener) { m_listener = listener; }

    // 把缓存中已知的时长应用到歌单数据模型 (渲染前调用)
    void ApplyCache();

    // 刷新后重建下标队列。全量扫描期间保留所有歌曲，否则只扫描未知时长。
    bool EnqueueMissing();

    // 全量重扫: 把所有歌曲入队; 已在全量扫描中或歌单为空时返回 false
    bool StartFullRescan();

    // 处理一首歌; 返回 true 表示队列中还有任务
    bool Step();

    bool IsRunning() const { return !m_pending.empty(); }
    bool IsFullScanRunning() const { return m_fullScan; }
    size_t PendingCount() const { return m_pending.size(); }

private:
    PlaylistManager& m_playlist;
    DurationCache& m_cache;
    ProbeFn m_probe;
    DurationScanListener* m_listener = nullptr;
    std::vector<int> m_pending;
    bool m_fullScan = false;
};
