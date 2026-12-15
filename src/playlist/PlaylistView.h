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

    // 处理 WM_NOTIFY; 返回应由父窗口返回的通知结果 (通常为 0)
    LRESULT HandleNotify(LPARAM lp);

    void Refresh();
    std::vector<int> Selected() const;
    const std::vector<int>& Visible() const { return m_filterMap; }
    void Mark(int index, bool paused, int scheduled);
    void Select(const std::vector<int>& indices);
    void SetFilterQuery(const std::wstring& query);
    const std::wstring& FilterQuery() const { return m_query; }

    // 列头点击: 切换排序方向、排序歌单并刷新
    void ApplyColumnClick(int column);
    void SetSortState(int column, bool ascending);
    int SortColumn() const { return m_sortColumn; }
    bool SortAscending() const { return m_sortAscending; }

    int PlaylistIndexAtRow(int row) const;
    bool IsPlayingRow(int row) const { return m_playing>=0 && PlaylistIndexAtRow(row)==m_playing; }
    bool IsPausedRow(int row) const { return IsPlayingRow(row) && m_paused; }
    // 列表单元格过长文本: 默认省略号; 悬停时滚动, 移开恢复省略号
    bool DrawMarqueeCell(HDC dc, int row, int subItem, COLORREF bkColor, COLORREF textColor);
    void ResetMarqueeAnimation();
    int RowForPlaylistIndex(int playlistIndex) const;
    void SelectPlaylistIndex(int playlistIndex);
    void UpdateRow(int playlistIndex);

    static constexpr int ROW_HEIGHT = 36;
    static constexpr int COLUMN_COUNT = 5;

private:
    void RebuildFilter();
    bool SearchMatches(int playlistIndex) const;
    void UpdateHeaders();
    void UpdateRowAtRow(int displayRow);

    // 列宽约束: 序号与时长固定, 中间列按权重分配并受最小宽度约束,
    // 总宽始终等于列表可用客户区宽度 (时长右边界贴齐)。
    void FitToClient();
    void ApplyAnchoredWidth(int anchor, int desired);
    int AutoFitWidth(int column) const;
    std::vector<int> FlexColumns() const;
    static int ColumnMin(int column);
    int UsableWidth() const;
    void SetColWidthGuarded(int column, int width);
    static LRESULT CALLBACK LvProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    PlaylistManager& m_playlist;
    PlaylistViewListener* m_listener = nullptr;
    HWND m_lv = nullptr;
    HWND m_header = nullptr;
    HINSTANCE m_hInst = nullptr;
    std::wstring m_query;
    std::vector<int> m_filterMap;
    int m_playing = -1, m_scheduled = -1;
    bool m_paused = false;
    int m_sortColumn = -1;
    bool m_sortAscending = true;
    bool m_applying = false;
    std::wstring CellText(int playlistIndex, int column) const;
    bool CellMetrics(int row, int subItem, RECT& cell, int& textWidth, int& view) const;
    bool OverflowCellAt(POINT pt, int& row, int& subItem) const;
    void EnsureMarqueeTimer();
    void StopMarqueeTimer();
    double m_weight[COLUMN_COUNT] = {0.0, 461.0, 247.0, 292.0, 0.0};
    double m_marqueeSeconds = 0.0;
    ULONGLONG m_marqueeLastTick = 0;
    bool m_marqueeTimerRunning = false;
    int m_marqueeHoverRow = -1;
    int m_marqueeHoverSubItem = -1;
};
