// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>
#include <string>
#include <vector>

class PlaylistManager;

// ============================================
// 播放列表视图
// ============================================
// 职责: ListView 的创建/布局、列头、排序、搜索过滤、行渲染、选中与定位。
// 不负责: 播放控制、右键菜单业务、状态持久化、时长扫描策略。
// 行号 ↔ 歌单下标的转换全部封装在本类内部。
class PlaylistViewListener {
public:
    virtual ~PlaylistViewListener() = default;

    // 双击某行 (参数为歌单下标)
    virtual void OnPlaylistItemActivated(int playlistIndex) {}
    // 点击列头 (视图已完成排序与刷新)
    virtual void OnPlaylistColumnClicked(int column) {}
    // 右键某行; 视图已选中该行, screenPt 为屏幕坐标
    virtual void OnPlaylistContextMenu(int playlistIndex, POINT screenPt) {}
    // 刷新前: 宿主可先把时长缓存应用到数据模型
    virtual void OnPlaylistRefreshStarting() {}
    // 刷新后: 宿主可重建时长扫描队列
    virtual void OnPlaylistRefreshed() {}
};

class PlaylistView {
public:
    explicit PlaylistView(PlaylistManager& playlist);

    void SetListener(PlaylistViewListener* listener) { m_listener = listener; }

    bool Create(HWND parent, HINSTANCE hInst);
    void SetFont(HFONT font);
    void Layout(int x, int y, int w, int h);
    HWND Hwnd() const { return m_lv; }

    // 处理 WM_NOTIFY; 返回 true 表示该通知属于本视图
    bool HandleNotify(LPARAM lp);

    void Refresh();
    void SetFilterQuery(const std::wstring& query);
    const std::wstring& FilterQuery() const { return m_query; }

    // 列头点击: 切换排序方向、排序歌单并刷新
    void ApplyColumnClick(int column);
    void SetSortState(int column, bool ascending);
    int SortColumn() const { return m_sortColumn; }
    bool SortAscending() const { return m_sortAscending; }

    int PlaylistIndexAtRow(int row) const;
    int RowForPlaylistIndex(int playlistIndex) const;
    void SelectPlaylistIndex(int playlistIndex);
    void UpdateRow(int playlistIndex);

    static constexpr int ROW_HEIGHT = 36;

private:
    void RebuildFilter();
    bool SearchMatches(int playlistIndex) const;
    void UpdateHeaders();
    void UpdateRowAtRow(int displayRow);

    PlaylistManager& m_playlist;
    PlaylistViewListener* m_listener = nullptr;
    HWND m_lv = nullptr;
    HINSTANCE m_hInst = nullptr;
    std::wstring m_query;
    std::vector<int> m_filterMap;
    int m_sortColumn = -1;
    bool m_sortAscending = true;
};
