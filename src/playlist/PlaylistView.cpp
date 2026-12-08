// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#define UNICODE
#define _UNICODE
#include "PlaylistView.h"
#include "PathUtil.h"
#include "PlaylistManager.h"
#include "Resource.h"
#include "TimeFormat.h"

#include <commctrl.h>
#include <windows.h>
#include <cstdio>
#include <cwctype>

namespace {

const wchar_t* COL_LABELS[4] = { L"#", L"标题", L"专辑", L"时长" };
// # / 标题 / 专辑 / 时长; 标题列在 Layout() 中随窗口宽度伸缩
const int COL_WIDTHS[4] = { 40, 280, 180, 80 };

// 纯搜索逻辑: 只要标题/歌手/专辑任一包含查询串即匹配
bool SearchMatchesText(const std::wstring& query,
                       const std::wstring& title,
                       const std::wstring& artist,
                       const std::wstring& album) {
    if (title.empty() && artist.empty() && album.empty())
        return true;
    if (query.empty()) return true;

    std::wstring q = query;
    for (auto& c : q) c = towlower(c);

    auto contains = [&](const std::wstring& s) -> bool {
        std::wstring ls = s;
        for (auto& c : ls) c = towlower(c);
        return ls.find(q) != std::wstring::npos;
    };
    return contains(title) || contains(artist) || contains(album);
}

}  // namespace

PlaylistView::PlaylistView(PlaylistManager& playlist) : m_playlist(playlist) {}

bool PlaylistView::Create(HWND parent, HINSTANCE hInst) {
    m_hInst = hInst;
    m_lv = CreateWindowExW(0, WC_LISTVIEWW, NULL,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER |
        LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL,
        0, 0, 0, 0, parent, (HMENU)IDC_PLAYLIST, hInst, NULL);
    if (!m_lv) return false;

    ListView_SetExtendedListViewStyle(m_lv,
        LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_HEADERDRAGDROP);

    HIMAGELIST himl = ImageList_Create(1, ROW_HEIGHT, ILC_COLOR32, 1, 1);
    ListView_SetImageList(m_lv, himl, LVSIL_SMALL);

    LVCOLUMNW lc = {};
    lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
    lc.fmt  = LVCFMT_LEFT;
    for (int i = 0; i < 4; i++) {
        lc.cx = COL_WIDTHS[i];
        lc.pszText = (LPWSTR)COL_LABELS[i];
        ListView_InsertColumn(m_lv, i, &lc);
    }
    return true;
}

void PlaylistView::SetFont(HFONT font) {
    if (m_lv) SendMessageW(m_lv, WM_SETFONT, (WPARAM)font, TRUE);
}

void PlaylistView::Layout(int x, int y, int w, int h) {
    if (!m_lv) return;
    SetWindowPos(m_lv, NULL, x, y, w, h, SWP_NOZORDER);

    RECT lvrc;
    GetClientRect(m_lv, &lvrc);
    int titleW = (lvrc.right - lvrc.left) -
                 (COL_WIDTHS[0] + COL_WIDTHS[2] + COL_WIDTHS[3]);
    if (titleW < 120) titleW = 120;
    ListView_SetColumnWidth(m_lv, 1, titleW);
}

bool PlaylistView::HandleNotify(LPARAM lp) {
    LPNMHDR nmh = (LPNMHDR)lp;
    if (!nmh || nmh->hwndFrom != m_lv) return false;

    switch (nmh->code) {
        case LVN_COLUMNCLICK: {
            LPNMLISTVIEW lv = (LPNMLISTVIEW)lp;
            if (m_listener) m_listener->OnPlaylistColumnClicked(lv->iSubItem);
            return true;
        }
        case NM_DBLCLK: {
            LPNMITEMACTIVATE ia = (LPNMITEMACTIVATE)lp;
            int idx = PlaylistIndexAtRow(ia->iItem);
            if (idx >= 0 && m_listener) m_listener->OnPlaylistItemActivated(idx);
            return true;
        }
        case NM_RCLICK: {
            LPNMITEMACTIVATE ia = (LPNMITEMACTIVATE)lp;
            int row = ia->iItem;
            int idx = PlaylistIndexAtRow(row);
            if (idx < 0) return true;

            ListView_SetItemState(m_lv, row,
                LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);

            POINT pt;
            GetCursorPos(&pt);
            if (m_listener) m_listener->OnPlaylistContextMenu(idx, pt);
            return true;
        }
    }
    return true;
}

int PlaylistView::PlaylistIndexAtRow(int row) const {
    if (row < 0 || row >= (int)m_filterMap.size()) return -1;
    return m_filterMap[row];
}

int PlaylistView::RowForPlaylistIndex(int playlistIndex) const {
    for (int i = 0; i < (int)m_filterMap.size(); i++) {
        if (m_filterMap[i] == playlistIndex) return i;
    }
    return -1;
}

void PlaylistView::SelectPlaylistIndex(int playlistIndex) {
    int row = RowForPlaylistIndex(playlistIndex);
    if (row < 0) return;
    ListView_SetItemState(m_lv, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(m_lv, row,
        LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(m_lv, row, FALSE);
}

void PlaylistView::SetFilterQuery(const std::wstring& query) {
    m_query = query;
    Refresh();
}

void PlaylistView::SetSortState(int column, bool ascending) {
    m_sortColumn = column;
    m_sortAscending = ascending;
}

void PlaylistView::ApplyColumnClick(int column) {
    if (column == m_sortColumn) {
        m_sortAscending = !m_sortAscending;
    } else {
        m_sortColumn = column;
        // 时长列首次点击按降序, 其余按升序 (与旧行为一致)
        m_sortAscending = (column != 3);
    }
    m_playlist.Sort(column, m_sortAscending);
    Refresh();
}

void PlaylistView::RebuildFilter() {
    m_filterMap.clear();
    m_filterMap.reserve(m_playlist.GetCount());
    for (int i = 0; i < m_playlist.GetCount(); i++)
        m_filterMap.push_back(i);

    if (!m_query.empty()) {
        std::vector<int> filtered;
        filtered.reserve(m_filterMap.size());
        for (int idx : m_filterMap) {
            if (SearchMatches(idx)) filtered.push_back(idx);
        }
        m_filterMap.swap(filtered);
    }
}

bool PlaylistView::SearchMatches(int playlistIndex) const {
    const auto& song = m_playlist.GetSong(playlistIndex);
    return SearchMatchesText(m_query, song.title, song.artist, song.album);
}

void PlaylistView::Refresh() {
    if (!m_lv) return;
    if (m_listener) m_listener->OnPlaylistRefreshStarting();

    SendMessageW(m_lv, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(m_lv);

    RebuildFilter();

    LVITEMW li = {};
    li.mask = LVIF_TEXT;
    for (int i = 0; i < (int)m_filterMap.size(); i++) {
        li.iItem = i;
        ListView_InsertItem(m_lv, &li);
        UpdateRowAtRow(i);
    }

    if (m_sortColumn >= 0) UpdateHeaders();

    SendMessageW(m_lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m_lv, NULL, TRUE);

    if (m_listener) m_listener->OnPlaylistRefreshed();
}

void PlaylistView::UpdateHeaders() {
    for (int i = 0; i < 4; i++) {
        std::wstring label = COL_LABELS[i];
        if (i == m_sortColumn)
            label += m_sortAscending ? L" ▲" : L" ▼";
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT;
        lc.pszText = &label[0];
        ListView_SetColumn(m_lv, i, &lc);
    }
}

void PlaylistView::UpdateRowAtRow(int displayRow) {
    if (displayRow < 0 || displayRow >= (int)m_filterMap.size()) return;
    int playlistIdx = m_filterMap[displayRow];
    const auto& song = m_playlist.GetSong(playlistIdx);

    wchar_t num[16];
    swprintf(num, 16, L"%d", displayRow + 1);
    ListView_SetItemText(m_lv, displayRow, 0, num);

    std::wstring display = song.title;
    if (!song.artist.empty())
        display = song.title + L" - " + song.artist;
    ListView_SetItemText(m_lv, displayRow, 1, &display[0]);

    std::wstring alb = song.album.empty() ? L"" : song.album;
    ListView_SetItemText(m_lv, displayRow, 2, &alb[0]);

    std::wstring dur = FormatDuration(song.duration);
    ListView_SetItemText(m_lv, displayRow, 3, &dur[0]);
}

void PlaylistView::UpdateRow(int playlistIndex) {
    int row = RowForPlaylistIndex(playlistIndex);
    if (row >= 0) UpdateRowAtRow(row);
}
