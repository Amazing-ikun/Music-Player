// SPDX-License-Identifier: GPL-3.0-only
#define UNICODE
#define _UNICODE
#include "PlaylistView.h"
#include "PathUtil.h"
#include "PlaylistManager.h"
#include "Resource.h"
#include "TimeFormat.h"
#include "Marquee.h"
#include "DialogUi.h"

#include <commctrl.h>
#include <windows.h>
#include <windowsx.h>
#include <cstdio>
#include <cwctype>
#include <cmath>
#include <algorithm>
#include <set>
#include <gdiplus.h>

namespace {

const wchar_t* COL_LABELS[] = {L"#", L"标题", L"歌手", L"专辑", L"时长"};
// 初始列宽仅作为列头创建值; 实际宽度由列宽约束按权重分配。
const int COL_WIDTHS[] = {44, 240, 145, 180, 75};
// 序号与时长固定, 中间列各有最小宽度, 防止被拖得过窄或挤出列表。
const int COL_FIXED[] = {44, 0, 0, 0, 75};
constexpr UINT WM_PV_REFRESH = WM_APP + 301;
const int COL_MIN[] = {44, 120, 80, 90, 75};
constexpr int ALBUM_MIN_WIDTH = 710;
constexpr int COL_BORDER_SLACK = 2;
constexpr wchar_t kVScrollClass[] = L"MusicPlayerVScroll";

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

void FillRectColor(HDC dc, const RECT& rc, COLORREF color) {
    HBRUSH br = CreateSolidBrush(color);
    FillRect(dc, &rc, br);
    DeleteObject(br);
}

void DrawPauseBarsCell(HDC dc, const RECT& rc, COLORREF color) {
    const int barW = 3, barH = 12, gap = 4;
    const int total = barW * 2 + gap;
    const int x = rc.left + ((rc.right - rc.left) - total) / 2;
    const int y = rc.top + ((rc.bottom - rc.top) - barH) / 2;
    HBRUSH brush = CreateSolidBrush(color);
    RECT left{x, y, x + barW, y + barH};
    RECT right{x + barW + gap, y, x + total, y + barH};
    FillRect(dc, &left, brush);
    FillRect(dc, &right, brush);
    DeleteObject(brush);
}

void FillRoundedPill(HDC dc, const RECT& r, COLORREF color) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    if (!Theme::EnsureGdiplus()) {
        int saved = SaveDC(dc);
        HBRUSH br = CreateSolidBrush(color);
        HPEN pen = CreatePen(PS_SOLID, 1, color);
        HGDIOBJ ob = SelectObject(dc, br);
        HGDIOBJ op = SelectObject(dc, pen);
        RoundRect(dc, r.left, r.top, r.right, r.bottom,
                  r.right - r.left, r.right - r.left);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(br);
        DeleteObject(pen);
        RestoreDC(dc, saved);
        return;
    }
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    const float x = (float)r.left, y = (float)r.top;
    const float w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
    const float rad = std::min(w, h) * 0.5f;
    GraphicsPath path;
    path.AddArc(x, y, rad * 2, rad * 2, 180, 90);
    path.AddArc(x + w - rad * 2, y, rad * 2, rad * 2, 270, 90);
    path.AddArc(x + w - rad * 2, y + h - rad * 2, rad * 2, rad * 2, 0, 90);
    path.AddArc(x, y + h - rad * 2, rad * 2, rad * 2, 90, 90);
    path.CloseFigure();
    SolidBrush brush(Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
    g.FillPath(&brush, &path);
}

}  // namespace

PlaylistView::PlaylistView(PlaylistManager& playlist) : m_playlist(playlist) {}

bool PlaylistView::Create(HWND parent, HINSTANCE hInst) {
    m_hInst = hInst;
    m_parent = parent;
    m_lv = CreateWindowExW(0, WC_LISTVIEWW, NULL,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPSIBLINGS |
        LVS_REPORT | LVS_SHOWSELALWAYS,
        0, 0, 0, 0, parent, (HMENU)IDC_PLAYLIST, hInst, NULL);
    if (!m_lv) return false;

    ListView_SetExtendedListViewStyle(m_lv,
        LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_HEADERDRAGDROP);



    m_header = ListView_GetHeader(m_lv);
    SetWindowSubclass(m_lv, &PlaylistView::LvProc, 1, (DWORD_PTR)this);

    LVCOLUMNW lc = {};
    lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
    lc.fmt  = LVCFMT_LEFT;
    for (int i = 0; i < COLUMN_COUNT; i++) {
        lc.fmt = i==4 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        lc.cx = COL_WIDTHS[i];
        lc.pszText = (LPWSTR)COL_LABELS[i];
        ListView_InsertColumn(m_lv, i, &lc);
    }
    m_header = ListView_GetHeader(m_lv);
    DialogUi::AttachHeader(m_header);
    if (m_header) SetWindowSubclass(m_header, &PlaylistView::HeaderProc, 2, (DWORD_PTR)this);
    ShowScrollBar(m_lv, SB_HORZ, FALSE);

    WNDCLASSEXW vc{};
    vc.cbSize = sizeof(vc);
    vc.lpfnWndProc = &PlaylistView::VScrollProc;
    vc.hInstance = hInst;
    vc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    vc.lpszClassName = kVScrollClass;
    RegisterClassExW(&vc);
    m_vscroll = CreateWindowExW(0, kVScrollClass, L"",
        WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0,
        parent, nullptr, hInst, this);
    return true;
}

void PlaylistView::SetFont(HFONT font) {
    if (!m_lv) return;
    m_px = UiDpi::For(m_lv);
    if (auto rows = ImageList_Create(1, m_px(ROW_HEIGHT), ILC_COLOR32, 1, 1)) {
        auto previous = ListView_SetImageList(m_lv, rows, LVSIL_SMALL);
        if (previous) ImageList_Destroy(previous);
    }
    SendMessageW(m_lv, WM_SETFONT, (WPARAM)font, TRUE);
}

int PlaylistView::ColumnMin(int column) const {
    return column >= 0 && column < COLUMN_COUNT ? m_px(COL_MIN[column]) : 0;
}

std::vector<int> PlaylistView::FlexColumns() const {
    std::vector<int> flex{1, 2};
    RECT rc{};
    if (m_lv && GetClientRect(m_lv, &rc) && rc.right >= m_px(ALBUM_MIN_WIDTH))
        flex.push_back(3);
    return flex;
}

void PlaylistView::SetColWidthGuarded(int column, int width) {
    if (!m_lv || column < 0 || column >= COLUMN_COUNT) return;
    if ((int)ListView_GetColumnWidth(m_lv, column) == width) return;
    bool prev = m_applying;
    m_applying = true;
    ListView_SetColumnWidth(m_lv, column, width);
    m_applying = prev;
}

LRESULT CALLBACK PlaylistView::LvProc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<PlaylistView*>(ref);
    if (msg == WM_NCDESTROY) {
        if (self && self->m_marqueeTimerRunning) KillTimer(h, 1);
        if (self && self->m_paintRgn) {
            DeleteObject(self->m_paintRgn);
            self->m_paintRgn = nullptr;
        }
        RemoveWindowSubclass(h, &PlaylistView::LvProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (self && msg == WM_PV_REFRESH) {
        self->m_refreshPosted = false;
        InvalidateRect(h, nullptr, FALSE);
        UpdateWindow(h);
        return 0;
    }
    if (self && msg == WM_PAINT) {
        // 在 BeginPaint 清空无效区之前保存本次需要重绘的区域,
        // CDDS_PREPAINT 里只能填充这块区域, 否则悬停/单元格更新等局部重绘
        // 会把整块列表背景刷成纯色而其他行不会被重画。
        HRGN rgn = CreateRectRgn(0, 0, 0, 0);
        int type = rgn ? GetUpdateRgn(h, rgn, FALSE) : ERROR;
        if (type == ERROR || type == NULLREGION) {
            if (rgn) DeleteObject(rgn);
            rgn = nullptr;
        }
        HRGN prev = self->m_paintRgn;
        self->m_paintRgn = rgn;
        LRESULT paintRes = DefSubclassProc(h, msg, wp, lp);
        self->m_paintRgn = prev;
        if (rgn) DeleteObject(rgn);
        return paintRes;
    }
    if (self && (msg == WM_PRINTCLIENT || msg == WM_PRINT)) {
        // PrintWindow / WM_PRINT 会整窗离屏绘制, 使用完整客户区作为背景绘制范围
        HRGN rgn = nullptr;
        if (!self->m_paintRgn) {
            RECT rc{};
            GetClientRect(h, &rc);
            rgn = CreateRectRgnIndirect(&rc);
            self->m_paintRgn = rgn;
        }
        LRESULT printRes = DefSubclassProc(h, msg, wp, lp);
        if (rgn) {
            if (self->m_paintRgn == rgn) self->m_paintRgn = nullptr;
            DeleteObject(rgn);
        }
        return printRes;
    }
    if (self && msg == WM_ERASEBKGND) {
        // 背景统一由 NM_CUSTOMDRAW 的 PREPAINT / 每个单元格绘制。
        // 这里不能整窗 FillRect: 部分重绘(如悬停一行)时传入的 HDC 可能是未裁剪的，
        // 会把整个列表先刷白而随后只重画被无效化的局部区域。
        return 1;
    }
    if (self && msg == WM_NOTIFY) {
        auto* nh = (NMHDR*)lp;
        if (nh && self->m_header && nh->hwndFrom == self->m_header && nh->code == NM_CUSTOMDRAW) {
            LRESULT res = 0;
            if (self->PaintHeaderCustomDraw((NMCUSTOMDRAW*)lp, res)) return res;
        }
    }
    if (self && msg == WM_TIMER && wp == 1) {
        ULONGLONG now = GetTickCount64();
        double dt = (now - self->m_marqueeLastTick) / 1000.0;
        self->m_marqueeLastTick = now;
        if (self->m_marqueeHoverRow < 0) {
            self->StopMarqueeTimer();
            return 0;
        }
        // 悬停期间窗口宽度/列宽变化可能导致文本不再溢出, 此时停止动画
        RECT cell{};
        int textWidth = 0, view = 0;
        if (!self->CellMetrics(self->m_marqueeHoverRow, self->m_marqueeHoverSubItem, cell, textWidth, view) ||
            textWidth <= view) {
            self->m_marqueeHoverRow = -1;
            self->m_marqueeHoverSubItem = -1;
            self->m_marqueeSeconds = 0.0;
            self->StopMarqueeTimer();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (dt > 0 && dt < 0.5) {
            self->m_marqueeSeconds += dt;
            self->InvalidateRow(self->m_marqueeHoverRow);
        }
        return 0;
    }
    if (self && (msg == WM_VSCROLL || msg == WM_MOUSEWHEEL || msg == WM_KEYDOWN ||
                 msg == WM_SYSKEYDOWN || msg == LVM_SCROLL)) {
        // 禁止 ListView 在滚动时把已绘制的壁纸像素直接平移显示:
        // 滚动期间暂时把列表窗口区域清空, 原生滚动无法把旧位图 blit 到屏幕;
        // 恢复窗口区域后立即整窗重绘并同步提交。不能使用 LockWindowUpdate,
        // 它会锁住顶层窗口并导致主界面背景在大窗口 DPI 缩放场景下闪白。
        HRGN emptyRgn = CreateRectRgn(0, 0, 0, 0);
        bool rgnSet = emptyRgn && SetWindowRgn(h, emptyRgn, FALSE) != 0;
        if (emptyRgn && !rgnSet) DeleteObject(emptyRgn);
        LRESULT scrollResult = DefSubclassProc(h, msg, wp, lp);
        self->UpdateScrollOverlay();
        if (rgnSet) SetWindowRgn(h, nullptr, FALSE);
        InvalidateRect(h, nullptr, FALSE);
        if (IsWindowVisible(h)) UpdateWindow(h);
        return scrollResult;
    }
    LRESULT result = DefSubclassProc(h, msg, wp, lp);
    if (self && msg == WM_MOUSEMOVE) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(h, &pt);
        int row = -1, sub = -1;
        if (!self->OverflowCellAt(pt, row, sub)) { row = -1; sub = -1; }
        if (row != self->m_marqueeHoverRow || sub != self->m_marqueeHoverSubItem) {
            self->m_marqueeHoverRow = row;
            self->m_marqueeHoverSubItem = sub;
            self->m_marqueeSeconds = 0.0;
            if (row >= 0) {
                self->EnsureMarqueeTimer();
            } else {
                self->StopMarqueeTimer();
            }
            if (row >= 0) self->InvalidateRow(row);
        }
    } else if (self && msg == WM_MOUSELEAVE) {
        if (self->m_marqueeHoverRow >= 0) {
            self->m_marqueeHoverRow = -1;
            self->m_marqueeHoverSubItem = -1;
            self->m_marqueeSeconds = 0.0;
            self->StopMarqueeTimer();
            InvalidateRect(h, nullptr, FALSE);
        }
    }
    if (self && !self->m_applying && (msg == WM_SIZE || msg == WM_NCCALCSIZE))
        self->FitToClient();
    if (self && msg == WM_SHOWWINDOW) {
        if (!wp) {
            if (self->m_vscroll) ShowWindow(self->m_vscroll, SW_HIDE);
            self->m_sbShown = false;
            self->m_sbHasInfo = false;
            self->m_sbDragging = false;
            self->m_sbHover = false;
        } else {
            self->UpdateScrollOverlay();
        }
    }
    if (self && (msg == WM_SIZE || msg == WM_NCCALCSIZE))
        self->UpdateScrollOverlay();
    if (self && (msg == WM_VSCROLL || msg == WM_MOUSEWHEEL || msg == WM_KEYDOWN ||
                 msg == WM_SYSKEYDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK))
        self->UpdateScrollOverlay(true);
    return result;
}

void PlaylistView::SetAppearance(const Theme::Palette& palette, bool wallpaper,
                                 WallpaperPainter painter, Theme::LocalForeground foreground) {
    m_palette = palette;
    m_useWallpaper = wallpaper;
    m_wallpaperPainter = std::move(painter);
    localForeground = std::move(foreground);
    RefreshAppearance();
}

void PlaylistView::RefreshAppearance() {
    if (!m_lv) return;
    ListView_SetBkColor(m_lv, m_palette.listBg);
    ListView_SetTextBkColor(m_lv, m_palette.listBg);
    InvalidateRect(m_lv, nullptr, FALSE);
    if (m_header) InvalidateRect(m_header, nullptr, TRUE);
    if (m_vscroll) InvalidateRect(m_vscroll, nullptr, FALSE);
    UpdateScrollOverlay();
}

LRESULT CALLBACK PlaylistView::HeaderProc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                          UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<PlaylistView*>(ref);
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, &PlaylistView::HeaderProc, id);
        return DefSubclassProc(h, msg, wp, lp);
    }
    if (self && msg == WM_ERASEBKGND) {
        HDC dc = (HDC)wp;
        RECT rc{};
        GetClientRect(h, &rc);
        if (dc) self->PaintHeaderBackdrop(dc, rc);
        return 1;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

void PlaylistView::PaintHeaderBackdrop(HDC dc, const RECT& rect) {
    if (!dc || rect.right <= rect.left || rect.bottom <= rect.top) return;
    if (m_useWallpaper && m_wallpaperPainter && m_header) {
        POINT origin{0, 0};
        MapWindowPoints(m_header, m_parent, &origin, 1);
        if (m_wallpaperPainter(dc, rect.left, rect.top, rect.right - rect.left,
                               rect.bottom - rect.top, origin.x + rect.left, origin.y + rect.top))
            return;
    }
    FillRectColor(dc, rect, m_palette.headerBg);
}

bool PlaylistView::PaintHeaderCustomDraw(NMCUSTOMDRAW* cd, LRESULT& result) {
    if (!cd || !m_header) return false;
    DWORD stage = cd->dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        RECT rc{};
        GetClientRect(m_header, &rc);
        PaintHeaderBackdrop(cd->hdc, rc);
        result = CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
        return true;
    }
    if (stage == CDDS_POSTPAINT) {
        // The native header fills the unused strip after drawing the last item.
        RECT tail{}, last{};
        GetClientRect(m_header, &tail);
        int index = Header_OrderToIndex(m_header, Header_GetItemCount(m_header) - 1);
        if (index >= 0 && Header_GetItemRect(m_header, index, &last)) {
            tail.left = last.right;
            PaintHeaderBackdrop(cd->hdc, tail);
        }
        result = CDRF_DODEFAULT;
        return true;
    }
    if ((stage & CDDS_ITEMPREPAINT) == CDDS_ITEMPREPAINT) {
        RECT rc = cd->rc;
        PaintHeaderBackdrop(cd->hdc, rc);
        if (rc.right > rc.left && Header_OrderToIndex(m_header, Header_GetItemCount(m_header) - 1) != (int)cd->dwItemSpec) {
            RECT line{rc.right - 1, rc.top + 6, rc.right, rc.bottom - 6};
            Theme::AlphaFillRect(cd->hdc, line, m_palette.headerBorder, 170);
        }
        HDITEMW hdi{};
        hdi.mask = HDI_TEXT | HDI_FORMAT;
        wchar_t buf[256]{};
        hdi.pszText = buf;
        hdi.cchTextMax = 256;
        SendMessageW(m_header, HDM_GETITEMW, cd->dwItemSpec, (LPARAM)&hdi);
        HFONT font = (HFONT)SendMessageW(m_header, WM_GETFONT, 0, 0);
        HGDIOBJ old = font ? SelectObject(cd->hdc, font) : nullptr;
        int saved = SaveDC(cd->hdc);
        SetBkMode(cd->hdc, TRANSPARENT);
        SetTextColor(cd->hdc, m_palette.headerText);
        RECT tr = rc;
        tr.left += 8;
        tr.right -= 8;
        UINT fmt = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (hdi.fmt & HDF_RIGHT) fmt |= DT_RIGHT;
        else if (hdi.fmt & HDF_CENTER) fmt |= DT_CENTER;
        else fmt |= DT_LEFT;
        if (localForeground) {
            RECT ink = tr;
            SIZE size{};
            GetTextExtentPoint32W(cd->hdc, buf, lstrlenW(buf), &size);
            if (fmt & DT_RIGHT) ink.left = std::max(tr.left, tr.right - size.cx);
            else if (!(fmt & DT_CENTER)) ink.right = std::min(tr.right, tr.left + size.cx);
            SetTextColor(cd->hdc, localForeground(m_header, ink, m_palette.headerText));
        }
        Theme::DrawLabel(m_palette.textStyle, cd->hdc, buf, -1, &tr, fmt);
        RestoreDC(cd->hdc, saved);
        if (old) SelectObject(cd->hdc, old);
        result = CDRF_SKIPDEFAULT;
        return true;
    }
    return false;
}

void PlaylistView::UpdateScrollOverlay(bool syncRepaint) {
    if (!m_lv || !m_vscroll) return;
    auto hideOverlay = [&]() {
        if (m_sbShown) {
            ShowWindow(m_vscroll, SW_HIDE);
            m_sbShown = false;
        }
        m_sbHasInfo = false;
        m_sbDragging = false;
        m_sbHover = false;
    };
    if (!IsWindowVisible(m_lv)) {
        hideOverlay();
        return;
    }
    RECT wr{}, cr{};
    GetWindowRect(m_lv, &wr);
    GetClientRect(m_lv, &cr);
    const int sbW = (int)((wr.right - wr.left) - cr.right);
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    const bool got = GetScrollInfo(m_lv, SB_VERT, &si) != FALSE;
    const bool need = got && sbW > 0 && si.nPage > 0 &&
                      (si.nMax - si.nMin + 1) > (int)si.nPage;
    if (!need) {
        hideOverlay();
        return;
    }

    POINT clientOrigin{0, 0};
    ClientToScreen(m_lv, &clientOrigin);
    POINT topRight{clientOrigin.x + cr.right, clientOrigin.y};
    ScreenToClient(m_parent, &topRight);
    const int listH = (int)(wr.bottom - wr.top);
    RECT newRect{topRight.x, topRight.y, topRight.x + sbW, topRight.y + listH};

    const bool infoChanged = !m_sbHasInfo || m_sbInfo.nPos != si.nPos ||
        m_sbInfo.nMin != si.nMin || m_sbInfo.nMax != si.nMax ||
        m_sbInfo.nPage != si.nPage;
    const bool moved = !m_sbShown ||
        m_sbCachedRect.left != newRect.left || m_sbCachedRect.top != newRect.top ||
        m_sbCachedRect.right != newRect.right || m_sbCachedRect.bottom != newRect.bottom;
    if (moved) {
        SetWindowPos(m_vscroll, HWND_TOP, newRect.left, newRect.top,
                     newRect.right - newRect.left, newRect.bottom - newRect.top,
                     SWP_NOACTIVATE | (m_sbShown ? 0 : SWP_SHOWWINDOW));
        m_sbShown = true;
        m_sbCachedRect = newRect;
    }
    m_sbInfo = si;
    m_sbHasInfo = true;
    // A drag already painted the thumb at the pointer position.
    if (moved || (infoChanged && !m_sbDragging)) InvalidateRect(m_vscroll, nullptr, FALSE);
    // 滚动后让列表整窗重绘一次: 自定义绘制背景只在有行/整体重绘时覆盖空白区,
    // 系统滚动只更新局部时底部空白可能露出默认背景(尤其是壁纸/深色主题)。
    if (infoChanged) {
        InvalidateRect(m_lv, nullptr, FALSE);
        // 滚动过程中同步完成整窗重绘, 避免原生滚动位移出的旧壁纸像素在下一帧短暂露出
        if (syncRepaint && IsWindowVisible(m_lv)) UpdateWindow(m_lv);
    }
}

bool PlaylistView::ScrollThumbRect(RECT& thumb) const {
    if (!m_vscroll || !m_sbHasInfo) return false;
    RECT rc{};
    GetClientRect(m_vscroll, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return false;
    const SCROLLINFO& si = m_sbInfo;
    if (si.nPage <= 0) return false;
    const int range = si.nMax - si.nMin + 1;
    if (range <= 0 || range <= (int)si.nPage) return false;
    const int marginY = 3;
    const int trackTop = rc.top + marginY;
    const int trackH = (rc.bottom - rc.top) - marginY * 2;
    if (trackH <= 0) return false;
    const int minThumb = std::min(trackH, std::max(26, (int)rc.right * 2));
    int thumbH = (int)std::lround((double)trackH * (double)si.nPage / (double)range);
    thumbH = std::clamp(thumbH, minThumb, trackH);
    const int maxPos = std::max(0, si.nMax - (int)si.nPage + 1 - si.nMin);
    const int pos = std::clamp((int)si.nPos - (int)si.nMin, 0, maxPos);
    const int travel = trackH - thumbH;
    const int y = trackTop + (maxPos > 0 && travel > 0
        ? (int)std::lround((double)pos / (double)maxPos * travel) : 0);
    const int top = m_sbDragging ? std::clamp(m_sbDragTop, trackTop, trackTop + travel) : y;
    thumb = RECT{rc.left, top, rc.right, top + thumbH};
    return true;
}

void PlaylistView::PaintScrollOverlay(HDC dc) {
    if (!dc || !m_vscroll) return;
    RECT rc{};
    GetClientRect(m_vscroll, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    bool painted = false;
    if (m_useWallpaper && m_wallpaperPainter) {
        POINT origin{0, 0};
        MapWindowPoints(m_vscroll, m_parent, &origin, 1);
        painted = m_wallpaperPainter(dc, 0, 0, rc.right, rc.bottom, origin.x, origin.y);
    }
    if (!painted) FillRectColor(dc, rc, m_palette.listBg);

    RECT thumb{};
    if (!ScrollThumbRect(thumb)) return;
    const int insetX = std::max(2, (int)rc.right / 5);
    RECT pill{thumb.left + insetX, thumb.top + 1, thumb.right - insetX, thumb.bottom - 1};
    if (pill.right <= pill.left) pill.right = pill.left + 1;
    if (pill.bottom <= pill.top) pill.bottom = pill.top + 1;
    COLORREF color = m_sbDragging ? m_palette.accentPressed
                                 : (m_sbHover ? m_palette.accent
                                              : Theme::Blend(m_palette.accent, m_palette.barBg, 0.25));
    FillRoundedPill(dc, pill, color);
}

void PlaylistView::ScrollToPos(int pos) {
    if (!m_lv || !m_sbHasInfo) return;
    const int minPos = m_sbInfo.nMin;
    const int maxPos = std::max(0, m_sbInfo.nMax - (int)m_sbInfo.nPage + 1 - m_sbInfo.nMin);
    pos = std::clamp(pos, minPos, minPos + maxPos);
    const int currentRow = ListView_GetTopIndex(m_lv);
    const int targetRow = std::max(0, pos - minPos);
    const int deltaRows = targetRow - currentRow;
    if (deltaRows == 0) return;
    int rowH = m_px(ROW_HEIGHT);
    RECT item{};
    if (ListView_GetItemRect(m_lv, currentRow, &item, LVIR_BOUNDS) && item.bottom > item.top)
        rowH = item.bottom - item.top;
    // LvProc synchronizes the range and repaints after LVM_SCROLL.
    SendMessageW(m_lv, LVM_SCROLL, 0, deltaRows * rowH);
}

void PlaylistView::OnScrollMouseDown(POINT pt) {
    if (!m_vscroll || !m_sbHasInfo) return;
    RECT thumb{};
    if (!ScrollThumbRect(thumb)) return;
    if (PtInRect(&thumb, pt)) {
        m_sbDragTop = thumb.top;
        m_sbPendingPos = -1;
        m_sbDragging = true;
        m_sbDragOffset = pt.y - thumb.top;
        SetCapture(m_vscroll);
        InvalidateRect(m_vscroll, nullptr, FALSE);
    } else {
        const int page = std::max(1, (int)m_sbInfo.nPage - 1);
        const int target = (pt.y < thumb.top) ? (int)m_sbInfo.nPos - page
                                              : (int)m_sbInfo.nPos + page;
        ScrollToPos(target);
    }
}

void PlaylistView::OnScrollMouseMove(POINT pt) {
    if (!m_vscroll) return;
    if (m_sbDragging) {
        RECT rc{}, thumb{};
        GetClientRect(m_vscroll, &rc);
        if (!ScrollThumbRect(thumb)) return;
        const int marginY = 3;
        const int trackTop = rc.top + marginY;
        const int trackH = (rc.bottom - rc.top) - marginY * 2;
        const int thumbH = thumb.bottom - thumb.top;
        const int travel = std::max(0, trackH - thumbH);
        const int newTop = std::clamp((int)pt.y - m_sbDragOffset, trackTop, trackTop + travel);
        const int maxPos = std::max(0, m_sbInfo.nMax - (int)m_sbInfo.nPage + 1 - m_sbInfo.nMin);
        const int target = m_sbInfo.nMin +
            (travel > 0 ? (int)std::lround((double)(newTop - trackTop) / travel * maxPos) : 0);
        // Keep the thumb pixel-accurate even when one row spans many pixels.
        // WM_PAINT consumes only the latest target after queued mouse moves.
        if (newTop != m_sbDragTop) {
            m_sbDragTop = newTop;
            m_sbPendingPos = target;
            InvalidateRect(m_vscroll, nullptr, FALSE);
            // Continuous input can starve low-priority WM_PAINT messages.
            if (GetTickCount64() - m_sbLastPaint >= 8) UpdateWindow(m_vscroll);
        }
        return;
    }
    RECT thumb{};
    const bool hover = ScrollThumbRect(thumb) && PtInRect(&thumb, pt);
    if (hover != m_sbHover) {
        m_sbHover = hover;
        InvalidateRect(m_vscroll, nullptr, FALSE);
    }
    if (!m_sbMouseTracked) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, m_vscroll, 0};
        if (TrackMouseEvent(&tme)) m_sbMouseTracked = true;
    }
}

void PlaylistView::OnScrollMouseUp(POINT pt) {
    if (!m_sbDragging) return;
    OnScrollMouseMove(pt);
    const int target = m_sbPendingPos;
    m_sbPendingPos = -1;
    if (target >= 0) ScrollToPos(target);
    m_sbDragging = false;
    if (GetCapture() == m_vscroll) ReleaseCapture();
    if (m_lv) SendMessageW(m_lv, WM_VSCROLL, MAKEWPARAM(SB_ENDSCROLL, 0), 0);
    UpdateScrollOverlay();
    if (m_vscroll) InvalidateRect(m_vscroll, nullptr, FALSE);
}

LRESULT CALLBACK PlaylistView::VScrollProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<PlaylistView*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return DefWindowProcW(h, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        if (self) {
            RECT rc{};
            GetClientRect(h, &rc);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = mem ? CreateCompatibleBitmap(dc, rc.right, rc.bottom) : nullptr;
            HGDIOBJ old = bmp ? SelectObject(mem, bmp) : nullptr;
            if (old) {
                self->PaintScrollOverlay(mem);
                BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
            } else {
                self->PaintScrollOverlay(dc);
            }
            if (bmp) DeleteObject(bmp);
            if (mem) DeleteDC(mem);
        }
        EndPaint(h, &ps);
        if (self && self->m_sbDragging && self->m_sbPendingPos >= 0) {
            const int target = self->m_sbPendingPos;
            self->m_sbPendingPos = -1;
            self->m_sbLastPaint = GetTickCount64();
            self->ScrollToPos(target);
        }
        return 0;
    }
    if (msg == WM_PRINTCLIENT) {
        if (self) self->PaintScrollOverlay((HDC)wp);
        return 0;
    }
    if (self) {
        switch (msg) {
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            self->OnScrollMouseDown(pt);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            self->OnScrollMouseDown(pt);
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            self->OnScrollMouseMove(pt);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            self->OnScrollMouseUp(pt);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (self->m_sbDragging && (HWND)lp != h) {
                self->m_sbDragging = false;
                self->m_sbPendingPos = -1;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSELEAVE:
            self->m_sbMouseTracked = false;
            if (self->m_sbHover) {
                self->m_sbHover = false;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (self->m_lv) {
                SendMessageW(self->m_lv, WM_MOUSEWHEEL, wp, lp);
                self->UpdateScrollOverlay();
            }
            return 0;
        default:
            break;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void PlaylistView::InvalidateRow(int row) {
    if (!m_lv || row < 0 || row >= (int)m_filterMap.size()) return;
    RECT rc{};
    if (ListView_GetItemRect(m_lv, row, &rc, LVIR_BOUNDS))
        InvalidateRect(m_lv, &rc, FALSE);
}

void PlaylistView::PaintBackdrop(HDC dc, const RECT& rect) {
    if (!m_lv || rect.right <= rect.left || rect.bottom <= rect.top) return;
    if (m_useWallpaper && m_wallpaperPainter) {
        POINT origin{0, 0};
        MapWindowPoints(m_lv, GetParent(m_lv), &origin, 1);
        if (m_wallpaperPainter(dc, rect.left, rect.top, rect.right - rect.left,
                               rect.bottom - rect.top, origin.x + rect.left, origin.y + rect.top))
            return;
    }
    FillRectColor(dc, rect, m_palette.listBg);
}

void PlaylistView::DrawThemedItem(NMLVCUSTOMDRAW* d, int row, int subItem) {
    if (!m_lv || !d || row < 0 || row >= (int)m_filterMap.size() ||
        subItem < 0 || subItem >= COLUMN_COUNT)
        return;
    HDC dc = d->nmcd.hdc;
    int playlistIdx = m_filterMap[row];
    RECT cell{};
    if (subItem == 0) {
        if (!ListView_GetItemRect(m_lv, row, &cell, LVIR_BOUNDS)) return;
        cell.right = cell.left + ListView_GetColumnWidth(m_lv, 0);
    } else {
        if (!ListView_GetSubItemRect(m_lv, row, subItem, LVIR_BOUNDS, &cell)) return;
    }
    if (cell.right <= cell.left || cell.bottom <= cell.top) return;

    bool selected = (ListView_GetItemState(m_lv, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;
    bool playing = IsPlayingRow(row);
    bool paused = IsPausedRow(row);

    int saved = SaveDC(dc);
    if (selected) {
        FillRectColor(dc, cell, m_palette.rowSelectedBg);
    } else {
        PaintBackdrop(dc, cell);
    }

    COLORREF color = selected ? m_palette.rowSelectedText
                              : (playing ? m_palette.accentOnSurface : m_palette.text);
    if (subItem == 0 && paused) {
        DrawPauseBarsCell(dc, cell, selected ? m_palette.rowSelectedText : m_palette.accentOnSurface);
        RestoreDC(dc, saved);
        return;
    }

    std::wstring text;
    if (subItem == 0) {
        if (playing) text = L"▶";
        else text = std::to_wstring(row + 1);
        if (!playing && !selected) color = m_palette.textSecondary;
    } else if (subItem >= 1 && subItem <= 3) {
        text = CellText(playlistIdx, subItem);
    } else if (subItem == 4) {
        const auto& song = m_playlist.GetSong(playlistIdx);
        text = FormatDuration(song.duration);
        if (!selected && !playing) color = m_palette.textSecondary;
    }
    if (text.empty()) { RestoreDC(dc, saved); return; }

    HFONT font = (HFONT)SendMessageW(m_lv, WM_GETFONT, 0, 0);
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    constexpr int pad = 6;
    RECT tr = cell;
    tr.left += pad;
    tr.right -= pad;
    UINT fmt = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
    if (subItem == 4) fmt |= DT_RIGHT;

    SIZE sz{};
    GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &sz);
    if (localForeground && !selected && !playing) {
        RECT ink = tr;
        if (fmt & DT_RIGHT) ink.left = std::max(tr.left, tr.right - sz.cx);
        else ink.right = std::min(tr.right, tr.left + sz.cx);
        ink.top += std::max(0L, (tr.bottom - tr.top - sz.cy) / 2);
        ink.bottom = std::min(tr.bottom, ink.top + sz.cy);
        SetTextColor(dc, localForeground(m_lv, ink, color));
    }
    const int view = (int)(cell.right - cell.left) - pad * 2;
    const bool marqueeHover = subItem >= 1 && subItem <= 3 &&
        row == m_marqueeHoverRow && subItem == m_marqueeHoverSubItem;
    const int style = selected || (playing && subItem == 0) ? 0 : m_palette.textStyle;
    if (marqueeHover && view > 0 && sz.cx > view) {
        int clipSaved = SaveDC(dc);
        IntersectClipRect(dc, cell.left, cell.top, cell.right, cell.bottom);
        const int x = Marquee::OffsetAt((unsigned long long)(m_marqueeSeconds * 1000.0),
                                        (int)sz.cx, view, false);
        RECT draw = cell;
        draw.left = cell.left + pad + x;
        draw.right = draw.left + sz.cx + 8;
        Theme::DrawLabel(style, dc, text.c_str(), (int)text.size(), &draw,
                         DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
        RestoreDC(dc, clipSaved);
    } else {
        if (!(fmt & DT_RIGHT)) fmt |= DT_LEFT;
        fmt |= DT_END_ELLIPSIS;
        Theme::DrawLabel(style, dc, text.c_str(), (int)text.size(), &tr, fmt);
    }
    if (oldFont) SelectObject(dc, oldFont);
    RestoreDC(dc, saved);
}

void PlaylistView::ResetMarqueeAnimation() {
    m_marqueeSeconds = 0.0;
    m_marqueeHoverRow = -1;
    m_marqueeHoverSubItem = -1;
    StopMarqueeTimer();
}

void PlaylistView::EnsureMarqueeTimer() {
    if (!m_lv || m_marqueeTimerRunning) return;
    m_marqueeLastTick = GetTickCount64();
    if (SetTimer(m_lv, 1, Marquee::kFrameMs, nullptr))
        m_marqueeTimerRunning = true;
}

void PlaylistView::StopMarqueeTimer() {
    if (!m_lv || !m_marqueeTimerRunning) return;
    KillTimer(m_lv, 1);
    m_marqueeTimerRunning = false;
}

std::wstring PlaylistView::CellText(int playlistIndex, int column) const {
    const auto& song = m_playlist.GetSong(playlistIndex);
    if (column == 1) {
        std::wstring display = song.title;
        if (song.missing) display += L" · 文件缺失";
        if (playlistIndex == m_scheduled) display += L" · 下一首";
        return display;
    }
    if (column == 2) return song.artist;
    if (column == 3) return song.album;
    return L"";
}

bool PlaylistView::CellMetrics(int row, int subItem, RECT& cell, int& textWidth, int& view) const {
    if (!m_lv || subItem < 1 || subItem > 3 ||
        row < 0 || row >= (int)m_filterMap.size()) return false;
    std::wstring text = CellText(m_filterMap[row], subItem);
    if (text.empty()) return false;
    if (!ListView_GetSubItemRect(m_lv, row, subItem, LVIR_BOUNDS, &cell)) return false;
    if (cell.right <= cell.left || cell.bottom <= cell.top) return false;
    HFONT font = (HFONT)SendMessageW(m_lv, WM_GETFONT, 0, 0);
    HDC dc = GetDC(m_lv);
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SIZE sz{};
    GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &sz);
    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(m_lv, dc);
    constexpr int pad = 6;
    textWidth = (int)sz.cx;
    view = (int)(cell.right - cell.left) - pad * 2;
    return view > 0;
}

bool PlaylistView::OverflowCellAt(POINT pt, int& row, int& subItem) const {
    if (!m_lv) return false;
    LVHITTESTINFO hti{};
    hti.pt = pt;
    ListView_SubItemHitTest(m_lv, &hti);
    row = hti.iItem;
    subItem = hti.iSubItem;
    if (row < 0 || subItem < 1 || subItem > 3) return false;
    RECT cell{};
    int textWidth = 0, view = 0;
    if (!CellMetrics(row, subItem, cell, textWidth, view)) return false;
    if (!PtInRect(&cell, pt)) return false;
    return textWidth > view;
}

bool PlaylistView::DrawMarqueeCell(HDC dc, int row, int subItem, COLORREF bkColor, COLORREF textColor) {
    if (!m_lv || subItem < 1 || subItem > 3 ||
        row < 0 || row >= (int)m_filterMap.size()) return false;
    std::wstring text = CellText(m_filterMap[row], subItem);
    if (text.empty()) return false;
    RECT cell{};
    if (!ListView_GetSubItemRect(m_lv, row, subItem, LVIR_BOUNDS, &cell)) return false;
    if (cell.right <= cell.left || cell.bottom <= cell.top) return false;
    HFONT font = (HFONT)SendMessageW(m_lv, WM_GETFONT, 0, 0);
    int saved = SaveDC(dc);
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SIZE sz{};
    GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &sz);
    constexpr int pad = 6;
    const int view = (int)(cell.right - cell.left) - pad * 2;
    if (view <= 0 || sz.cx <= view) {
        if (oldFont) SelectObject(dc, oldFont);
        RestoreDC(dc, saved);
        return false;
    }
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, bkColor);
    FillRect(dc, &cell, (HBRUSH)GetStockObject(DC_BRUSH));
    const bool hovered = row == m_marqueeHoverRow && subItem == m_marqueeHoverSubItem;
    int clipSaved = SaveDC(dc);
    IntersectClipRect(dc, cell.left, cell.top, cell.right, cell.bottom);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, textColor);
    if (hovered) {
        // 悬停时立即开始从右向左滚动
        const int x = Marquee::OffsetAt((unsigned long long)(m_marqueeSeconds * 1000.0),
                                        (int)sz.cx, view, false);
        RECT draw = cell;
        draw.left = cell.left + pad + x;
        draw.right = draw.left + sz.cx + 8;
        DrawTextW(dc, text.c_str(), (int)text.size(), &draw,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    } else {
        // 未悬停时使用省略号显示
        RECT draw = cell;
        draw.left += pad;
        draw.right -= pad;
        DrawTextW(dc, text.c_str(), (int)text.size(), &draw,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    RestoreDC(dc, clipSaved);
    if (oldFont) SelectObject(dc, oldFont);
    RestoreDC(dc, saved);
    return true;
}

void PlaylistView::FitToClient() {
    if (!m_lv || m_applying) return;
    RECT rc{};
    GetClientRect(m_lv, &rc);
    if (rc.right <= 0) return;
    const bool showAlbum = rc.right >= m_px(ALBUM_MIN_WIDTH);
    const int usable = std::max(0, (int)rc.right - COL_BORDER_SLACK);
    const std::vector<int> flex = FlexColumns();
    const int flexAvail = std::max(0, usable - m_px(COL_FIXED[0]) - m_px(COL_FIXED[4]));
    int widths[COLUMN_COUNT] = {};
    widths[0] = m_px(COL_FIXED[0]);
    widths[4] = m_px(COL_FIXED[4]);
    widths[3] = 0;

    int minSum = 0;
    for (int c : flex) minSum += ColumnMin(c);
    if (flexAvail <= minSum) {
        // 极端窄宽: 按最小值等比压缩, 至少保证总宽不溢出。
        int used = 0;
        for (size_t i = 0; i < flex.size(); ++i) {
            int c = flex[i];
            int w = i + 1 == flex.size() ? flexAvail - used
                                         : flexAvail * ColumnMin(c) / std::max(1, minSum);
            widths[c] = std::max(0, w);
            used += widths[c];
        }
    } else {
        std::vector<int> active = flex;
        int remaining = flexAvail;
        while (!active.empty()) {
            double sumW = 0.0;
            for (int c : active) sumW += std::max(1.0, m_weight[c]);
            bool clamped = false;
            for (auto it = active.begin(); it != active.end();) {
                int c = *it;
                int w = (int)std::floor(remaining * std::max(1.0, m_weight[c]) / sumW);
                if (w < ColumnMin(c)) {
                    widths[c] = ColumnMin(c);
                    remaining -= widths[c];
                    it = active.erase(it);
                    clamped = true;
                } else {
                    ++it;
                }
            }
            if (clamped) continue;
            int used = 0;
            int best = active.front();
            for (int c : active) {
                int w = (int)std::floor(remaining * std::max(1.0, m_weight[c]) / sumW);
                widths[c] = std::max(ColumnMin(c), w);
                used += widths[c];
                if (m_weight[c] > m_weight[best]) best = c;
            }
            widths[best] += remaining - used;
            break;
        }
    }
    if (!showAlbum) widths[3] = 0;

    for (int i = 0; i < COLUMN_COUNT; ++i)
        SetColWidthGuarded(i, widths[i]);
    ShowScrollBar(m_lv, SB_HORZ, FALSE);
}

void PlaylistView::ApplyAnchoredWidth(int anchor, int desired) {
    if (!m_lv || m_applying) return;
    RECT rc{};
    GetClientRect(m_lv, &rc);
    const bool showAlbum = rc.right >= m_px(ALBUM_MIN_WIDTH);
    const std::vector<int> flex = FlexColumns();
    if (std::find(flex.begin(), flex.end(), anchor) == flex.end()) {
        FitToClient();
        return;
    }
    const int usable = std::max(0, (int)rc.right - COL_BORDER_SLACK);
    const int flexAvail = std::max(0, usable - m_px(COL_FIXED[0]) - m_px(COL_FIXED[4]));
    int minSum = 0;
    for (int c : flex) minSum += ColumnMin(c);
    if (flexAvail < minSum) {
        FitToClient();
        return;
    }

    int widths[COLUMN_COUNT] = {};
    for (int i = 0; i < COLUMN_COUNT; ++i)
        widths[i] = (int)ListView_GetColumnWidth(m_lv, i);
    widths[0] = m_px(COL_FIXED[0]);
    widths[4] = m_px(COL_FIXED[4]);
    if (!showAlbum) widths[3] = 0;
    for (int c : flex)
        if (c != anchor) widths[c] = std::max(widths[c], ColumnMin(c));

    int othersMin = 0;
    for (int c : flex) if (c != anchor) othersMin += ColumnMin(c);
    const int minA = ColumnMin(anchor);
    const int maxA = std::max(minA, flexAvail - othersMin);
    widths[anchor] = std::clamp(desired, minA, maxA);

    int othersSum = 0;
    for (int c : flex) if (c != anchor) othersSum += widths[c];
    int need = (flexAvail - widths[anchor]) - othersSum;

    if (need != 0) {
        // 优先由视觉上相邻的列让出/接收宽度, 其次再考虑其余弹性列。
        int order[COLUMN_COUNT] = {0, 1, 2, 3, 4};
        if (m_header) {
            int current[COLUMN_COUNT] = {0, 1, 2, 3, 4};
            if (Header_GetOrderArray(m_header, COLUMN_COUNT, current) &&
                std::is_permutation(current, current + COLUMN_COUNT, order))
                std::copy(current, current + COLUMN_COUNT, order);
        }
        int anchorPos = 0;
        for (int i = 0; i < COLUMN_COUNT; ++i) if (order[i] == anchor) { anchorPos = i; break; }
        std::vector<int> seq;
        for (int p = anchorPos + 1; p < COLUMN_COUNT; ++p)
            if (order[p] != anchor && std::find(flex.begin(), flex.end(), order[p]) != flex.end())
                seq.push_back(order[p]);
        for (int p = anchorPos - 1; p >= 0; --p)
            if (order[p] != anchor && std::find(flex.begin(), flex.end(), order[p]) != flex.end())
                seq.push_back(order[p]);

        if (need > 0) {
            double sumW = 0.0;
            for (int c : seq) sumW += std::max(1.0, m_weight[c]);
            int distributed = 0;
            for (size_t k = 0; k < seq.size(); ++k) {
                int c = seq[k];
                int add = k + 1 == seq.size()
                    ? need - distributed
                    : (int)std::floor(need * std::max(1.0, m_weight[c]) / sumW);
                widths[c] += add;
                distributed += add;
            }
            need = 0;
        } else {
            int shrink = -need;
            for (int c : seq) {
                int can = widths[c] - ColumnMin(c);
                if (can <= 0) continue;
                int take = std::min(can, shrink);
                widths[c] -= take;
                shrink -= take;
                if (shrink == 0) break;
            }
            if (shrink > 0) {
                widths[anchor] = std::max(minA, widths[anchor] - shrink);
                shrink = 0;
            }
            need = 0;
        }
    }

    // 精确对齐总宽 (消除舍入/极端情况下的 1px 差值)
    int sumFlex = 0;
    for (int c : flex) sumFlex += widths[c];
    if (sumFlex != flexAvail) {
        int diff = flexAvail - sumFlex;
        if (sumFlex + diff >= minSum) {
            int target = anchor;
            if (widths[target] + diff < minA || widths[target] + diff > maxA) target = 1;
            if (std::find(flex.begin(), flex.end(), target) != flex.end())
                widths[target] += diff;
        }
    }

    for (int i = 0; i < COLUMN_COUNT; ++i)
        SetColWidthGuarded(i, widths[i]);
    for (int c : flex)
        m_weight[c] = std::max(1, widths[c]);
}

int PlaylistView::AutoFitWidth(int column) const {
    if (!m_lv || column < 0 || column >= COLUMN_COUNT) return 0;
    HDC dc = GetDC(m_lv);
    HFONT font = (HFONT)SendMessageW(m_lv, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
    auto measure = [&](const wchar_t* text, int len) {
        if (len <= 0) return 0;
        SIZE sz{};
        GetTextExtentPoint32W(dc, text, len, &sz);
        return (int)sz.cx;
    };
    int maxW = measure(COL_LABELS[column], (int)wcslen(COL_LABELS[column]));
    wchar_t buf[1024];
    LVITEMW item{};
    item.mask = LVIF_TEXT;
    item.iSubItem = column;
    item.pszText = buf;
    item.cchTextMax = 1024;
    const int rows = (int)m_filterMap.size();
    for (int r = 0; r < rows; ++r) {
        int len = (int)SendMessageW(m_lv, LVM_GETITEMTEXTW, (WPARAM)r, (LPARAM)&item);
        maxW = std::max(maxW, measure(buf, len));
    }
    if (old) SelectObject(dc, old);
    ReleaseDC(m_lv, dc);
    return maxW + 24;
}

void PlaylistView::SetLayoutRedraw(bool enabled) {
    // Resizing can synchronously scroll old cell pixels while columns are
    // fitted. Keep the header and rows frozen until the final widths are set.
    SendMessageW(m_lv, WM_SETREDRAW, enabled, 0);
    if (m_header) SendMessageW(m_header, WM_SETREDRAW, enabled, 0);
    if (enabled) {
        FitToClient();
        UpdateScrollOverlay();
    }
}

void PlaylistView::Layout(int x, int y, int w, int h) {
    if (!m_lv) return;
    // 位置/尺寸变化由调用方在布局完成后统一刷新, 避免移动途中短暂露出空白
    SetWindowPos(m_lv, NULL, x, y, w, h, SWP_NOZORDER|SWP_NOREDRAW);
    FitToClient();
    UpdateScrollOverlay();
}

LRESULT PlaylistView::HandleNotify(LPARAM lp) {
    LPNMHDR nmh = (LPNMHDR)lp;
    if (!nmh) return 0;

    if (m_header && nmh->hwndFrom == m_header) {
        switch (nmh->code) {
        case HDN_ITEMCHANGINGW: {
            auto h = (NMHEADERW*)lp;
            if (m_applying || !h->pitem || !(h->pitem->mask & HDI_WIDTH)) return 0;
            const int col = h->iItem;
            if (col < 0 || col >= COLUMN_COUNT) return 0;
            const std::vector<int> flex = FlexColumns();
            if (std::find(flex.begin(), flex.end(), col) == flex.end())
                return TRUE;   // 固定列 (#/时长) 与隐藏的专辑列不可拖动
            RECT rc{};
            GetClientRect(m_lv, &rc);
            const int usable = std::max(0, (int)rc.right - COL_BORDER_SLACK);
            const int flexAvail = std::max(0, usable - m_px(COL_FIXED[0]) - m_px(COL_FIXED[4]));
            int othersMin = 0;
            for (int c : flex) if (c != col) othersMin += ColumnMin(c);
            const int minW = ColumnMin(col);
            const int maxW = std::max(minW, flexAvail - othersMin);
            h->pitem->cxy = std::clamp(h->pitem->cxy, minW, maxW);
            // 列宽拖动期间 ListView 会平移已有单元格像素(其中包含壁纸背景),
            // 整窗重绘可避免壁纸像素随列一起被搬移而错位。
            InvalidateRect(m_lv, nullptr, FALSE);
            if (!m_refreshPosted) {
                m_refreshPosted = true;
                PostMessageW(m_lv, WM_PV_REFRESH, 0, 0);
            }
            return 0;
        }
        case HDN_ITEMCHANGEDW: {
            auto h = (NMHEADERW*)lp;
            if (m_applying || !h->pitem || !(h->pitem->mask & HDI_WIDTH)) return 0;
            ApplyAnchoredWidth(h->iItem, h->pitem->cxy);
            InvalidateRect(m_lv, nullptr, FALSE);
            if (!m_refreshPosted) {
                m_refreshPosted = true;
                PostMessageW(m_lv, WM_PV_REFRESH, 0, 0);
            }
            return 0;
        }
        case HDN_DIVIDERDBLCLICKW: {
            auto h = (NMHEADERW*)lp;
            if (!m_applying) {
                const int col = h->iItem;
                const std::vector<int> flex = FlexColumns();
                if (col >= 0 && col < COLUMN_COUNT &&
                    std::find(flex.begin(), flex.end(), col) != flex.end()) {
                    ApplyAnchoredWidth(col, AutoFitWidth(col));
                }
            }
            return TRUE;   // 由本视图自行约束自动列宽
        }
        case HDN_ENDDRAG: {
            auto h = (NMHEADERW*)lp;
            if (m_applying || !h->pitem || !(h->pitem->mask & HDI_ORDER)) return 0;
            const int item = h->iItem, newPos = h->pitem->iOrder;
            if (item < 0 || item >= COLUMN_COUNT || newPos < 0 || newPos >= COLUMN_COUNT)
                return 0;
            int order[COLUMN_COUNT] = {0, 1, 2, 3, 4};
            int current[COLUMN_COUNT] = {0, 1, 2, 3, 4};
            if (m_header && Header_GetOrderArray(m_header, COLUMN_COUNT, current) &&
                std::is_permutation(current, current + COLUMN_COUNT, order))
                std::copy(current, current + COLUMN_COUNT, order);
            int proposed[COLUMN_COUNT] = {};
            int n = 0;
            for (int i = 0; i < COLUMN_COUNT; ++i)
                if (order[i] != item) proposed[n++] = order[i];
            for (int i = COLUMN_COUNT - 1; i > newPos; --i)
                proposed[i] = proposed[i - 1];
            proposed[newPos] = item;
            if (proposed[0] != 0 || proposed[COLUMN_COUNT - 1] != 4)
                return TRUE;   // 保持序号在最左、时长在最右
            return 0;
        }
        default:
            return 0;
        }
    }

    if (nmh->hwndFrom != m_lv) return 0;

    if (nmh->code == NM_CUSTOMDRAW) {
        auto* d = (NMLVCUSTOMDRAW*)lp;
        DWORD stage = d->nmcd.dwDrawStage;
        if (stage == CDDS_PREPAINT) {
            RECT rc{};
            GetClientRect(m_lv, &rc);
            HDC dc = d->nmcd.hdc;
            if (m_paintRgn) {
                int saved = SaveDC(dc);
                ExtSelectClipRgn(dc, m_paintRgn, RGN_AND);
                PaintBackdrop(dc, rc);
                RestoreDC(dc, saved);
            }
            return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYSUBITEMDRAW;
        }
        if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
            DrawThemedItem(d, (int)d->nmcd.dwItemSpec, d->iSubItem);
            return CDRF_SKIPDEFAULT;
        }
        if ((stage & CDDS_ITEMPREPAINT) == CDDS_ITEMPREPAINT) {
            return CDRF_NOTIFYSUBITEMDRAW;
        }
        return CDRF_DODEFAULT;
    }

    switch (nmh->code) {
        case LVN_COLUMNCLICK: {
            LPNMLISTVIEW lv = (LPNMLISTVIEW)lp;
            if (m_listener) m_listener->OnPlaylistColumnClicked(lv->iSubItem);
            return 0;
        }
        case NM_DBLCLK: {
            LPNMITEMACTIVATE ia = (LPNMITEMACTIVATE)lp;
            int idx = PlaylistIndexAtRow(ia->iItem);
            if (idx >= 0 && m_listener) m_listener->OnPlaylistItemActivated(idx);
            return 0;
        }
        case NM_RCLICK: {
            LPNMITEMACTIVATE ia = (LPNMITEMACTIVATE)lp;
            int row = ia->iItem;
            int idx = PlaylistIndexAtRow(row);
            if (idx < 0) return 0;

            if (!ListView_GetItemState(m_lv, row, LVIS_SELECTED))
                ListView_SetItemState(m_lv, -1, 0, LVIS_SELECTED);
            ListView_SetItemState(m_lv, row,
                LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);

            POINT pt;
            GetCursorPos(&pt);
            if (m_listener) m_listener->OnPlaylistContextMenu(idx, pt);
            return 0;
        }
    }
    return 0;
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
    UpdateScrollOverlay();
}

void PlaylistView::SetFilterQuery(const std::wstring& query) {
    auto selected = Selected();
    m_query = query;
    Refresh();
    Select(selected);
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
        m_sortAscending = true;
    }
    auto selected = Selected();
    Refresh();
    Select(selected);
}

std::vector<int> PlaylistView::Selected() const {
    std::vector<int> result;
    for (int i = -1; (i = ListView_GetNextItem(m_lv, i, LVNI_SELECTED)) >= 0; )
        result.push_back(PlaylistIndexAtRow(i));
    return result;
}
void PlaylistView::Select(const std::vector<int>& indices) {
    std::set<int> selected(indices.begin(), indices.end());
    for (int i = 0; i < (int)m_filterMap.size(); ++i)
        if (selected.contains(m_filterMap[i]))
            ListView_SetItemState(m_lv, i, LVIS_SELECTED, LVIS_SELECTED);
}
void PlaylistView::Mark(int index, bool paused, int scheduled) {
    if (index == m_playing && paused == m_paused && scheduled == m_scheduled) return;
    int old = m_playing, oldNext = m_scheduled;
    m_playing = index;
    m_scheduled = scheduled;
    m_paused = paused;
    for (int i : {old, oldNext, index, scheduled}) if (i >= 0 && i < m_playlist.GetCount()) UpdateRow(i);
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
    if (m_sortColumn < 0) return;
    std::stable_sort(m_filterMap.begin(), m_filterMap.end(), [&](int i, int j) {
        if (!m_sortAscending) std::swap(i, j);
        auto& a = m_playlist.GetSong(i);
        auto& b = m_playlist.GetSong(j);
        switch (m_sortColumn) {
        case 1: return _wcsicmp(a.title.c_str(), b.title.c_str()) < 0;
        case 2: return _wcsicmp(a.artist.c_str(), b.artist.c_str()) < 0;
        case 3: return _wcsicmp(a.album.c_str(), b.album.c_str()) < 0;
        case 4: return a.duration < b.duration;
        default: return i < j;
        }
    });
}

bool PlaylistView::SearchMatches(int playlistIndex) const {
    const auto& song = m_playlist.GetSong(playlistIndex);
    return SearchMatchesText(m_query, song.title, song.artist, song.album + L" " + PathUtil::DisplayName(song.filePath));
}

void PlaylistView::Refresh() {
    if (!m_lv) return;
    ResetMarqueeAnimation();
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
    FitToClient();
    UpdateScrollOverlay();
    InvalidateRect(m_lv, NULL, TRUE);

    if (m_listener) m_listener->OnPlaylistRefreshed();
}

void PlaylistView::UpdateHeaders() {
    for (int i = 0; i < 5; i++) {
        std::wstring label = COL_LABELS[i];
        if (i == m_sortColumn && (i || !m_sortAscending))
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
    if (playlistIdx == m_playing) wcscpy(num, m_paused ? L"暂停" : L"▶");
    ListView_SetItemText(m_lv, displayRow, 0, num);

    std::wstring display = song.title;
    if (song.missing) display += L" · 文件缺失";
    if (playlistIdx == m_scheduled) display += L" · 下一首";
    ListView_SetItemText(m_lv, displayRow, 1, display.data());
    ListView_SetItemText(m_lv, displayRow, 2, const_cast<wchar_t*>(song.artist.c_str()));
    ListView_SetItemText(m_lv, displayRow, 3, const_cast<wchar_t*>(song.album.c_str()));
    std::wstring dur = FormatDuration(song.duration);
    ListView_SetItemText(m_lv, displayRow, 4, &dur[0]);
}

void PlaylistView::UpdateRow(int playlistIndex) {
    int row = RowForPlaylistIndex(playlistIndex);
    if (row >= 0) UpdateRowAtRow(row);
}
