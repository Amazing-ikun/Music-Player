// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "StatusBadges.h"
#include "UiDpi.h"
#include <windows.h>
#include <commctrl.h>
#include <functional>
#include <string>
#include <vector>
#include "Theme.h"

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
    void SetLayoutRedraw(bool enabled);
    HWND Hwnd() const { return m_lv; }

    // 主题与壁纸外观: 壁纸回调参数为 (dc, dstX, dstY, w, h, mainClientX, mainClientY)
    using WallpaperPainter = std::function<bool(HDC, int, int, int, int, int, int)>;
    void SetAppearance(const Theme::Palette& palette, bool wallpaper,
                       WallpaperPainter painter, Theme::LocalForeground foreground, COLORREF background);
    void RefreshAppearance();

    // 处理 WM_NOTIFY; 返回应由父窗口返回的通知结果 (通常为 0)
    LRESULT HandleNotify(LPARAM lp);

    void Refresh();
    std::vector<int> Selected() const;
    const std::vector<int>& PlaybackOrder() const { return m_order; }
    const std::vector<int>& Visible() const { return m_filterMap; }
    void Mark(int index, bool paused, int scheduled, int stopAfter);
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
    UiDpi m_px{96};
    int ColumnMin(int column) const;
    int UsableWidth() const;
    void SetColWidthGuarded(int column, int width);
    static LRESULT CALLBACK LvProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    PlaylistManager& m_playlist;
    PlaylistViewListener* m_listener = nullptr;
    HWND m_lv = nullptr;
    HWND m_header = nullptr;
    HINSTANCE m_hInst = nullptr;
    std::wstring m_query;
    std::vector<int> m_order, m_filterMap;
    int m_playing = -1, m_scheduled = -1, m_stopAfter = -1;
    bool m_paused = false;
    int m_sortColumn = -1;
    bool m_sortAscending = true;
    bool m_applying = false;
    std::wstring CellText(int playlistIndex, int column) const;
    bool CellMetrics(int row, int subItem, RECT& cell, int& textWidth, int& view) const;
    bool OverflowCellAt(POINT pt, int& row, int& subItem) const;
    void EnsureMarqueeTimer();
    void StopMarqueeTimer();
    void PaintBackdrop(HDC dc, const RECT& rect);
    void DrawThemedItem(NMLVCUSTOMDRAW* d, int row, int subItem);
    void InvalidateRow(int row);
    // 列头与自绘竖向滚动条统一跟随主题/壁纸
    void PaintHeaderBackdrop(HDC dc, const RECT& rect);
    bool PaintHeaderCustomDraw(NMCUSTOMDRAW* cd, LRESULT& result);
    void PaintScrollOverlay(HDC dc);
    void UpdateScrollOverlay(bool syncRepaint = false);
    bool ScrollThumbRect(RECT& thumb) const;
    void OnScrollMouseDown(POINT pt);
    void OnScrollMouseMove(POINT pt);
    void OnScrollMouseUp(POINT pt);
    void ScrollToPos(int pos);
    static LRESULT CALLBACK HeaderProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK VScrollProc(HWND, UINT, WPARAM, LPARAM);
    Theme::Palette m_palette;
    bool m_useWallpaper = false;
    StatusBadges::Palette m_badges{};
    WallpaperPainter m_wallpaperPainter;
    Theme::LocalForeground localForeground;
    double m_weight[COLUMN_COUNT] = {0.0, 461.0, 247.0, 292.0, 0.0};
    double m_marqueeSeconds = 0.0;
    ULONGLONG m_marqueeLastTick = 0;
    bool m_marqueeTimerRunning = false;
    int m_marqueeHoverRow = -1;
    int m_marqueeHoverSubItem = -1;
    // 当前 WM_PAINT 的无效区域; 自定义绘制背景时仅填充该区域, 避免部分重绘时整窗刷白。
    HRGN m_paintRgn = nullptr;
    bool m_refreshPosted = false;
    // 自绘竖向滚动条 (覆盖系统原生滚动条, 同步其滚动信息)
    HWND m_parent = nullptr;
    HWND m_vscroll = nullptr;
    SCROLLINFO m_sbInfo{};
    RECT m_sbCachedRect{};
    bool m_sbHasInfo = false;
    bool m_sbShown = false;
    bool m_sbDragging = false;
    int m_sbDragOffset = 0;
    int m_sbDragTop = 0;
    int m_sbPendingPos = -1;
    ULONGLONG m_sbLastPaint = 0;
    bool m_sbHover = false;
    bool m_sbMouseTracked = false;
};
