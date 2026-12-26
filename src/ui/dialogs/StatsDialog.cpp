// SPDX-License-Identifier: GPL-3.0-only
#define UNICODE
#define _UNICODE
#include "UiDpi.h"
#include "Dialogs.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "ListeningHistory.h"
#include "PathUtil.h"
#include "Resource.h"

#include <commctrl.h>
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

// ---- 统计窗口 + 导出 ----

namespace {

constexpr int IDC_STATS_RADIO_7       = 300;
constexpr int IDC_STATS_RADIO_30      = 301;
constexpr int IDC_STATS_RADIO_CUSTOM  = 302;
constexpr int IDC_STATS_RADIO_ALL     = 303;
constexpr int IDC_STATS_REFRESH       = 304;
constexpr int IDC_STATS_EXPORT        = 305;
constexpr int IDC_STATS_ANNUAL        = 306;
constexpr int IDC_STATS_DATE_START    = 310;
constexpr int IDC_STATS_DATE_END      = 311;
constexpr int IDC_STATS_LABEL_START   = 312;
constexpr int IDC_STATS_LABEL_END     = 313;
constexpr int IDC_STATS_TOTAL         = 400;

constexpr int IDC_EXPORT_CSV          = 600;
constexpr int IDC_EXPORT_JSON         = 601;
constexpr int IDC_EXPORT_DAILY        = 602;
constexpr int IDC_EXPORT_WEEKLY       = 603;
constexpr int IDC_EXPORT_TOP          = 604;
constexpr int IDC_EXPORT_TOTAL        = 605;

}  // namespace

struct StatsDlgCtx {
    StatsData data;
    HINSTANCE hInst = nullptr;
    HWND hDlg = nullptr;
    int rangeDays = 30;
    bool useCalendarRange = false;
    bool useAllRange = false;
    SYSTEMTIME calStart{}, calEnd{};
    bool dtpGuard = false;

    HFONT font = nullptr, smallFont = nullptr, titleFont = nullptr, sectionFont = nullptr, totalFont = nullptr;
    HWND hTitle = nullptr, hSubTitle = nullptr;
    HWND hRadio7 = nullptr, hRadio30 = nullptr, hRadioAll = nullptr, hRadioCustom = nullptr;
    HWND hDtpStart = nullptr, hDtpEnd = nullptr;
    HWND hLabelStart = nullptr, hLabelEnd = nullptr;
    HWND hRefresh = nullptr, hExport = nullptr, hClose = nullptr;
    HWND hAnnual = nullptr;
    HWND hDayList = nullptr, hWeekList = nullptr, hPlayCountList = nullptr;
    HWND hLabelDay = nullptr, hLabelWeek = nullptr, hLabelPlay = nullptr;
    HWND hLabelTotal = nullptr, hTotalText = nullptr;
    std::vector<std::wstring> playCountPaths;
    std::vector<std::wstring> playCountDisplay;
};

struct ExportCtx {
    HWND hDlg = nullptr;
    HFONT font = nullptr, smallFont = nullptr, titleFont = nullptr, sectionFont = nullptr;
    HWND hRadioCsv = nullptr, hRadioJson = nullptr;
    HWND hChkDaily = nullptr, hChkWeekly = nullptr, hChkTop = nullptr, hChkTotal = nullptr;
    HWND hErr = nullptr;
    HWND hOk = nullptr, hCancel = nullptr;
    bool asCsv = true;
    bool includeDaily = true, includeWeekly = true, includeTopSongs = true, includeTotal = true;
    int result = 0;
};

static void FormatListenTime(double seconds, wchar_t* buf, int bufLen) {
    int total = (int)seconds;
    int h = total / 3600;
    int m = (total % 3600) / 60;
    int s = total % 60;
    if (h > 0) swprintf(buf, bufLen, L"%d小时%d分%d秒", h, m, s);
    else if (m > 0) swprintf(buf, bufLen, L"%d分%d秒", m, s);
    else swprintf(buf, bufLen, L"%d秒", s);
}

static void ComputeStatsRange(const StatsDlgCtx* ctx, std::string& from, std::string& to) {
    time_t now_t = time(NULL);
    struct tm tm_now = *localtime(&now_t);
    char fromBuf[32], toBuf[32];
    if (ctx->useAllRange) {
        std::string earliest = ctx->data.history->GetEarliestDate();
        if (earliest.empty()) {
            snprintf(fromBuf, sizeof(fromBuf), "%04d-%02d-%02d",
                     tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday);
        } else {
            snprintf(fromBuf, sizeof(fromBuf), "%s", earliest.c_str());
        }
        snprintf(toBuf, sizeof(toBuf), "%04d-%02d-%02d",
                 tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday);
    } else if (ctx->useCalendarRange) {
        snprintf(fromBuf, sizeof(fromBuf), "%04d-%02d-%02d",
                 ctx->calStart.wYear, ctx->calStart.wMonth, ctx->calStart.wDay);
        snprintf(toBuf, sizeof(toBuf), "%04d-%02d-%02d",
                 ctx->calEnd.wYear, ctx->calEnd.wMonth, ctx->calEnd.wDay);
    } else {
        tm_now.tm_mday -= ctx->rangeDays - 1; // Both endpoints are inclusive.
        tm_now.tm_isdst = -1;
        mktime(&tm_now);
        snprintf(fromBuf, sizeof(fromBuf), "%04d-%02d-%02d",
                 tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday);
        struct tm tm_today = *localtime(&now_t);
        snprintf(toBuf, sizeof(toBuf), "%04d-%02d-%02d",
                 tm_today.tm_year + 1900, tm_today.tm_mon + 1, tm_today.tm_mday);
    }
    from = fromBuf;
    to = toBuf;
}

static SYSTEMTIME DateFromNow(int days) {
    time_t now = time(NULL);
    struct tm tm = *localtime(&now);
    tm.tm_mday += days;
    tm.tm_isdst = -1;
    mktime(&tm);
    SYSTEMTIME st = {};
    st.wYear  = tm.tm_year + 1900;
    st.wMonth = tm.tm_mon + 1;
    st.wDay   = tm.tm_mday;
    return st;
}

static void SyncDtpToRange(StatsDlgCtx* c) {
    if (!c->hDtpStart || !c->hDtpEnd) return;
    SYSTEMTIME endSt = DateFromNow(0);
    SYSTEMTIME startSt = DateFromNow(1 - c->rangeDays);
    c->calStart = startSt;
    c->calEnd = endSt;
    c->dtpGuard = true;
    SendMessageW(c->hDtpStart, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&startSt);
    SendMessageW(c->hDtpEnd,   DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&endSt);
    c->dtpGuard = false;
}

static bool ValidateCustomRange(StatsDlgCtx* c, HWND hDlg) {
    SYSTEMTIME nowSt = DateFromNow(0);
    auto toInt = [](const SYSTEMTIME& s) -> int {
        return (int)s.wYear * 10000 + (int)s.wMonth * 100 + (int)s.wDay;
    };
    int endN = toInt(c->calEnd);
    int startN = toInt(c->calStart);
    int todayN = toInt(nowSt);

    bool changed = false;
    if (endN > todayN) {
        MessageBoxW(hDlg, L"终止日期不能超过今天，已自动修正。", L"日期范围", MB_OK | MB_ICONINFORMATION);
        c->calEnd = nowSt;
        changed = true;
    }
    if (startN > endN) {
        MessageBoxW(hDlg, L"起始日期晚于终止日期，已自动修正。", L"日期范围", MB_OK | MB_ICONINFORMATION);
        c->calStart = c->calEnd;
        changed = true;
    }
    if (changed) {
        c->dtpGuard = true;
        SendMessageW(c->hDtpStart, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&c->calStart);
        SendMessageW(c->hDtpEnd,   DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM)&c->calEnd);
        c->dtpGuard = false;
    }
    return true;
}

static std::vector<HWND> RangeRadios(StatsDlgCtx* c) {
    return { c->hRadioAll, c->hRadio7, c->hRadio30, c->hRadioCustom };
}

static void LayoutStatsControls(StatsDlgCtx* c, int clientW, int clientH) {
    if (!c || !c->hDlg) return;
    auto px = UiDpi::For(c->hDlg);
    clientW = px.logical(clientW);
    clientH = px.logical(clientH);
    const int margin = 24;
    // 顶栏位置固定; 分组列表按高度比例分配
    MoveDialogControl(c->hTitle, margin, 14, std::max(100, clientW - margin * 2), 30, TRUE);
    MoveDialogControl(c->hSubTitle, margin, 46, std::max(100, clientW - margin * 2), 20, TRUE);

    int filterY = 92;
    if (c->hRadioAll) MoveDialogControl(c->hRadioAll, margin, filterY, 74, 28, TRUE);
    if (c->hRadio7) MoveDialogControl(c->hRadio7, margin + 80, filterY, 74, 28, TRUE);
    if (c->hRadio30) MoveDialogControl(c->hRadio30, margin + 160, filterY, 82, 28, TRUE);
    if (c->hRadioCustom) MoveDialogControl(c->hRadioCustom, margin + 248, filterY, 96, 28, TRUE);

    int dateY = filterY + 40;
    if (c->hLabelStart) MoveDialogControl(c->hLabelStart, margin, dateY + 4, 40, 20, TRUE);
    if (c->hDtpStart) MoveDialogControl(c->hDtpStart, margin + 44, dateY, 138, 28, TRUE);
    if (c->hLabelEnd) MoveDialogControl(c->hLabelEnd, margin + 198, dateY + 4, 40, 20, TRUE);
    if (c->hDtpEnd) MoveDialogControl(c->hDtpEnd, margin + 242, dateY, 138, 28, TRUE);
    if (c->hRefresh) MoveDialogControl(c->hRefresh, clientW - margin - 96, dateY - 2, 96, 32, TRUE);

    int listTop = 218;
    int btnH = 34;
    int btnY = clientH - 20 - btnH;
    int areaBottom = btnY - 14;
    int labelH = 24, gap = 10;
    int listsTotal = std::max(68, areaBottom - listTop - 3 * labelH - 2 * gap);
    int extra = listsTotal - 68;
    int hDay = 24 + extra * 130 / 290;
    int hWeek = 20 + extra * 70 / 290;
    int hPlay = std::max(24, listsTotal - hDay - hWeek);

    int listW = std::max(200, clientW - margin * 2);
    int y = listTop;
    if (c->hLabelDay) MoveDialogControl(c->hLabelDay, margin, y, listW, labelH, TRUE);
    y += labelH;
    if (c->hDayList) MoveDialogControl(c->hDayList, margin, y, listW, hDay, TRUE);
    y += hDay + gap;
    if (c->hLabelWeek) MoveDialogControl(c->hLabelWeek, margin, y, listW, labelH, TRUE);
    y += labelH;
    if (c->hWeekList) MoveDialogControl(c->hWeekList, margin, y, listW, hWeek, TRUE);
    y += hWeek + gap;
    if (c->hLabelPlay) MoveDialogControl(c->hLabelPlay, margin, y, listW, labelH, TRUE);
    y += labelH;
    if (c->hPlayCountList) MoveDialogControl(c->hPlayCountList, margin, y, listW, hPlay, TRUE);

    int closeW = 96, exportW = 124;
    if (c->hAnnual) MoveDialogControl(c->hAnnual, clientW - margin - closeW - 24 - 2*exportW, btnY, exportW, btnH, TRUE);
    if (c->hClose) MoveDialogControl(c->hClose, clientW - margin - closeW, btnY, closeW, btnH, TRUE);
    if (c->hExport) MoveDialogControl(c->hExport, clientW - margin - closeW - 12 - exportW, btnY, exportW, btnH, TRUE);

    // 总计行位于标题下方
    if (c->hLabelTotal) MoveDialogControl(c->hLabelTotal, margin, 180, 60, 28, TRUE);
    if (c->hTotalText) MoveDialogControl(c->hTotalText, margin + 64, 176, std::max(120, clientW - margin * 2 - 64), 34, TRUE);

    // 列表列宽自适应
    // Round column boundaries only once. Three independently rounded widths
    // can exceed the client by a pixel and trigger a horizontal scrollbar.
    auto fitColumns = [](HWND list, int first, int second) {
        RECT rc{};
        if (!list || !GetClientRect(list, &rc) || rc.right <= second) return;
        ListView_SetColumnWidth(list, 0, first);
        ListView_SetColumnWidth(list, 1, second-first);
        ListView_SetColumnWidth(list, 2, rc.right-second);
    };
    fitColumns(c->hDayList, px(listW*36/100), px(listW*58/100));
    fitColumns(c->hWeekList, px(listW*22/100), px(listW*66/100));
    fitColumns(c->hPlayCountList, px(std::max(44, listW*8/100)),
               px(listW - std::max(64, listW*14/100)));
}

static void RefreshRanking(StatsDlgCtx* ctx);

static void RefreshStatsDisplay(StatsDlgCtx* ctx) {
    std::string fromDate, toDate;
    ComputeStatsRange(ctx, fromDate, toDate);

    auto daily = ctx->data.history->GetDailyRecords(fromDate, toDate);
    double total = ctx->data.history->GetTotalSeconds(fromDate, toDate);
    auto weekly = ctx->data.history->GetWeeklySummaries(fromDate, toDate);

    ListView_DeleteAllItems(ctx->hDayList);
    for (size_t i = 0; i < daily.size(); i++) {
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = (int)i;
        item.pszText = (LPWSTR)daily[i].date.c_str();
        ListView_InsertItem(ctx->hDayList, &item);
        ListView_SetItemText(ctx->hDayList, (int)i, 1, (LPWSTR)daily[i].weekday.c_str());
        wchar_t tbuf[64];
        FormatListenTime(daily[i].seconds, tbuf, 64);
        ListView_SetItemText(ctx->hDayList, (int)i, 2, tbuf);
    }

    ListView_DeleteAllItems(ctx->hWeekList);
    for (size_t i = 0; i < weekly.size(); i++) {
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = (int)i;
        item.pszText = (LPWSTR)weekly[i].label.c_str();
        ListView_InsertItem(ctx->hWeekList, &item);
        ListView_SetItemText(ctx->hWeekList, (int)i, 1, (LPWSTR)weekly[i].dateRange.c_str());
        wchar_t tbuf[64];
        FormatListenTime(weekly[i].seconds, tbuf, 64);
        ListView_SetItemText(ctx->hWeekList, (int)i, 2, tbuf);
    }

    RefreshRanking(ctx);
    wchar_t tbuf[128], label[256];
    FormatListenTime(total, tbuf, 128);
    swprintf(label, 256, L"总计: %ls", tbuf);
    SetWindowTextW(ctx->hTotalText, label);
}

static void RefreshRanking(StatsDlgCtx* ctx) {
    std::string fromDate, toDate;
    ComputeStatsRange(ctx, fromDate, toDate);
    bool includesLegacy = false;
    auto sorted = ctx->data.plays->TopSongs(fromDate, toDate, ctx->useAllRange, &includesLegacy);
    SetWindowTextW(ctx->hLabelPlay, includesLegacy ? L"常听排行（包含旧版数据）" : L"常听排行");
    ListView_DeleteAllItems(ctx->hPlayCountList);
    ctx->playCountPaths.clear();
    ctx->playCountDisplay.clear();
    int limit = static_cast<int>(sorted.size());
    ctx->playCountPaths.reserve(limit);
    ctx->playCountDisplay.reserve(limit);
    for (int i = 0; i < limit; i++) {
        wchar_t rank[8];
        swprintf(rank, 8, L"%d", i + 1);
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = rank;
        ListView_InsertItem(ctx->hPlayCountList, &item);
        ctx->playCountPaths.push_back(sorted[i].first);
        ctx->playCountDisplay.push_back(PathUtil::DisplayName(sorted[i].first));
        ListView_SetItemText(ctx->hPlayCountList, i, 1, (LPWSTR)ctx->playCountDisplay.back().c_str());
        wchar_t cnt[16];
        swprintf(cnt, 16, L"%d", sorted[i].second);
        ListView_SetItemText(ctx->hPlayCountList, i, 2, cnt);
    }

}

static void DoExportStats(StatsDlgCtx* statsCtx, bool asCsv,
                          bool includeDaily, bool includeWeekly,
                          bool includeTopSongs, bool includeTotal) {
    std::string fromDate, toDate;
    ComputeStatsRange(statsCtx, fromDate, toDate);

    StatsExportData data;
    data.dailyRecords = statsCtx->data.history->GetDailyRecords(fromDate, toDate);
    data.weeklyRecords = statsCtx->data.history->GetWeeklySummaries(fromDate, toDate);
    data.totalSeconds = statsCtx->data.history->GetTotalSeconds(fromDate, toDate);

    if (includeTopSongs)
        for (const auto& [path, count] : statsCtx->data.plays->TopSongs(fromDate, toDate, statsCtx->useAllRange))
            data.topSongs.push_back({ PathUtil::DisplayName(path), count });

    ExportOptions opt;
    opt.asCsv = asCsv;
    opt.includeDaily = includeDaily;
    opt.includeWeekly = includeWeekly;
    opt.includeTopSongs = includeTopSongs;
    opt.includeTotal = includeTotal;
    std::string content = asCsv ? data.ToCsv(opt) : data.ToJson(opt);

    wchar_t filePath[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize  = sizeof(ofn);
    ofn.hwndOwner    = statsCtx->hDlg;
    ofn.lpstrFile    = filePath;
    ofn.nMaxFile     = MAX_PATH;
    ofn.lpstrFilter  = L"CSV 文件 (*.csv)\0*.csv\0JSON 文件 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
    ofn.nFilterIndex = asCsv ? 1 : 2;
    ofn.lpstrDefExt  = asCsv ? L"csv" : L"json";
    ofn.Flags        = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;

    HANDLE hFile = CreateFileW(filePath, GENERIC_WRITE, 0, NULL,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        MessageBoxW(statsCtx->hDlg, L"无法写入文件。", L"导出失败", MB_OK | MB_ICONERROR);
        return;
    }
    DWORD written;
    const BYTE bomUtf8[] = { 0xEF, 0xBB, 0xBF };
    WriteFile(hFile, bomUtf8, 3, &written, NULL);
    WriteFile(hFile, content.c_str(), (DWORD)content.size(), &written, NULL);
    CloseHandle(hFile);

    std::wstring msg = L"统计数据已导出到:\n" + std::wstring(filePath);
    MessageBoxW(statsCtx->hDlg, msg.c_str(), L"导出完成", MB_OK | MB_ICONINFORMATION);
}

// ============ 导出子窗口 ============

static LRESULT CALLBACK ExportStatsDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* c = (ExportCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) {
        DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        const auto& p = Theme::Current();
        RECT cr{};
        GetClientRect(hDlg, &cr);
        const auto px = UiDpi::For(hDlg);
        HBRUSH br = CreateSolidBrush(p.divider);
        RECT l1{px(24), px(70), cr.right - px(24), px(71)};
        FillRect(dc, &l1, br);
        DeleteObject(br);
        EndPaint(hDlg, &ps);
        return 0;
    }
    if (msg == Theme::kMsgThemeChanged) {
        RedrawWindow(hDlg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORBTN) {
        if (HBRUSH br = DialogUi::HandleCtlColor(msg, wp, lp)) return (LRESULT)br;
    }
    if (msg == WM_DRAWITEM) {
        auto* d = (DRAWITEMSTRUCT*)lp;
        if (d && d->CtlType == ODT_BUTTON) {
            DialogUi::DrawButton(*d);
            return TRUE;
        }
    }
    if (!c) return DefWindowProcW(hDlg, msg, wp, lp);
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_DESTROY) {
        DialogUi::DestroyFont(c->font);
        DialogUi::DestroyFont(c->smallFont);
        DialogUi::DestroyFont(c->titleFont);
        DialogUi::DestroyFont(c->sectionFont);
        return 0;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) {
            bool chkDaily = DialogUi::IsChecked(c->hChkDaily);
            bool chkWeekly = DialogUi::IsChecked(c->hChkWeekly);
            bool chkTop = DialogUi::IsChecked(c->hChkTop);
            bool chkTotal = DialogUi::IsChecked(c->hChkTotal);
            if (!chkDaily && !chkWeekly && !chkTop && !chkTotal) {
                SetWindowTextW(c->hErr, L"请至少勾选一项导出内容。");
                DialogUi::SetTextRole(c->hErr, DialogUi::RoleDanger);
                InvalidateRect(c->hErr, nullptr, TRUE);
                return 0;
            }
            c->result = 1;
            c->asCsv = DialogUi::IsChecked(c->hRadioCsv);
            c->includeDaily = chkDaily;
            c->includeWeekly = chkWeekly;
            c->includeTopSongs = chkTop;
            c->includeTotal = chkTotal;
            DestroyWindow(hDlg);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
        if (id == IDC_EXPORT_CSV || id == IDC_EXPORT_JSON) {
            DialogUi::SelectRadio({c->hRadioCsv, c->hRadioJson}, (HWND)lp);
            return 0;
        }
        if (id == IDC_EXPORT_DAILY || id == IDC_EXPORT_WEEKLY ||
            id == IDC_EXPORT_TOP || id == IDC_EXPORT_TOTAL) {
            HWND b = (HWND)lp;
            if (b) DialogUi::ToggleCheck(b);
            SetWindowTextW(c->hErr, L"");
            InvalidateRect(c->hErr, nullptr, TRUE);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

static void ShowExportStatsDialog(HINSTANCE hInst, StatsDlgCtx* statsCtx) {
    const wchar_t DLG_CLASS[] = L"ExportStatsDlg";
    constexpr int clientW = 440, clientH = 392;

    auto* ctx = new ExportCtx();
    ctx->font = DialogUi::CreateFontPx(14);
    ctx->smallFont = DialogUi::CreateFontPx(12);
    ctx->titleFont = DialogUi::CreateFontPx(18, true);
    ctx->sectionFont = DialogUi::CreateFontPx(14, true);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = statsCtx->hDlg;
    spec.className = DLG_CLASS;
    spec.title = L"导出统计数据";
    spec.proc = ExportStatsDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(ctx->font);
        DialogUi::DestroyFont(ctx->smallFont);
        DialogUi::DestroyFont(ctx->titleFont);
        DialogUi::DestroyFont(ctx->sectionFont);
        delete ctx;
        UnregisterDialogClass(hInst, DLG_CLASS);
        return;
    }
    ctx->hDlg = hDlg;

    auto addLabel = [&](const wchar_t* text, HFONT f, int x, int y, int w, int h, int role) {
        HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                 x, y, w, h, hDlg, nullptr, hInst, nullptr);
        if (f) SendMessageW(s, WM_SETFONT, (WPARAM)f, TRUE);
        DialogUi::SetTextRole(s, role);
        return s;
    };
    addLabel(L"导出统计数据", ctx->titleFont, 24, 14, 380, 28, DialogUi::RolePrimary);
    addLabel(L"选择导出格式与内容", ctx->smallFont, 24, 46, 380, 20, DialogUi::RoleSecondary);
    addLabel(L"导出格式", ctx->sectionFont, 24, 80, 200, 24, DialogUi::RolePrimary);
    ctx->hRadioCsv = DialogUi::CreateButton(hDlg, hInst, L"CSV (Excel)", IDC_EXPORT_CSV,
                                            24, 108, 140, 28, DialogUi::KindRadio, ctx->font);
    ctx->hRadioJson = DialogUi::CreateButton(hDlg, hInst, L"JSON", IDC_EXPORT_JSON,
                                             184, 108, 120, 28, DialogUi::KindRadio, ctx->font);
    DialogUi::SetChecked(ctx->hRadioCsv, true);

    addLabel(L"导出内容", ctx->sectionFont, 24, 148, 200, 24, DialogUi::RolePrimary);
    ctx->hChkDaily = DialogUi::CreateButton(hDlg, hInst, L"每日听歌记录 (日期/星期/时长)",
                                            IDC_EXPORT_DAILY, 24, 176, clientW - 48, 28,
                                            DialogUi::KindCheck, ctx->font);
    ctx->hChkWeekly = DialogUi::CreateButton(hDlg, hInst, L"每周统计 (周次/日期范围/时长)",
                                             IDC_EXPORT_WEEKLY, 24, 208, clientW - 48, 28,
                                             DialogUi::KindCheck, ctx->font);
    ctx->hChkTop = DialogUi::CreateButton(hDlg, hInst, L"常听歌曲排行 (前 20)",
                                          IDC_EXPORT_TOP, 24, 240, clientW - 48, 28,
                                          DialogUi::KindCheck, ctx->font);
    ctx->hChkTotal = DialogUi::CreateButton(hDlg, hInst, L"总计",
                                            IDC_EXPORT_TOTAL, 24, 272, clientW - 48, 28,
                                            DialogUi::KindCheck, ctx->font);
    DialogUi::SetChecked(ctx->hChkDaily, true);
    DialogUi::SetChecked(ctx->hChkWeekly, true);
    DialogUi::SetChecked(ctx->hChkTop, true);
    DialogUi::SetChecked(ctx->hChkTotal, true);

    ctx->hErr = addLabel(L"", ctx->smallFont, 24, 306, clientW - 48, 18, DialogUi::RoleDanger);

    ctx->hOk = DialogUi::CreateButton(hDlg, hInst, L"导出", IDOK,
                                      clientW - 24 - 96 - 12 - 96, 336, 96, 34,
                                      DialogUi::KindPush, ctx->font, DialogUi::kFlagPrimary);
    ctx->hCancel = DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL,
                                          clientW - 24 - 96, 336, 96, 34,
                                          DialogUi::KindPush, ctx->font);

    HWND hOwner = GetWindow(statsCtx->hDlg, GW_OWNER);
    InitDialogDpi(hDlg);
    RunModalDialog(hDlg, statsCtx->hDlg, hOwner);

    if (ctx->result == 1) {
        DoExportStats(statsCtx, ctx->asCsv,
            ctx->includeDaily, ctx->includeWeekly, ctx->includeTopSongs, ctx->includeTotal);
    }
    delete ctx;
    UnregisterDialogClass(hInst, DLG_CLASS);
}

// ============ 统计主窗口 ============

static LRESULT CALLBACK StatsDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* c = (StatsDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_GETMINMAXINFO) {
        MINMAXINFO* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = UiDpi::For(hDlg)(680);
        mmi->ptMinTrackSize.y = UiDpi::For(hDlg)(500);
        mmi->ptMaxTrackSize.x = UiDpi::For(hDlg)(1400);
        mmi->ptMaxTrackSize.y = UiDpi::For(hDlg)(1200);
        return 0;
    }
    if (msg == WM_SIZE && wp != SIZE_MINIMIZED && c) {
        LayoutStatsControls(c, LOWORD(lp), HIWORD(lp));
        return 0;
    }
    if (msg == WM_ERASEBKGND) {
        DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        const auto& p = Theme::Current();
        RECT cr{};
        GetClientRect(hDlg, &cr);
        const auto px = UiDpi::For(hDlg);
        HBRUSH br = CreateSolidBrush(p.divider);
        RECT l1{px(24), px(78), cr.right - px(24), px(79)};
        RECT l2{px(24), px(168), cr.right - px(24), px(169)};
        FillRect(dc, &l1, br);
        FillRect(dc, &l2, br);
        DeleteObject(br);
        EndPaint(hDlg, &ps);
        return 0;
    }
    if (msg == Theme::kMsgThemeChanged) {
        if (c) {
            DialogUi::ApplyListViewTheme(c->hDayList);
            DialogUi::ApplyListViewTheme(c->hWeekList);
            DialogUi::ApplyListViewTheme(c->hPlayCountList);
        }
        RedrawWindow(hDlg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORBTN) {
        if (HBRUSH br = DialogUi::HandleCtlColor(msg, wp, lp)) return (LRESULT)br;
    }
    if (msg == WM_DRAWITEM) {
        auto* d = (DRAWITEMSTRUCT*)lp;
        if (d && d->CtlType == ODT_BUTTON) {
            DialogUi::DrawButton(*d);
            return TRUE;
        }
    }
    if (!c) return DefWindowProcW(hDlg, msg, wp, lp);
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_DESTROY) {
        HWND hOwner = GetWindow(hDlg, GW_OWNER);
        if (hOwner && IsWindow(hOwner)) PostMessage(hOwner, WM_APP_BRING_TO_TOP, 0, 0);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        auto* ctx = (StatsDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
        if (ctx) {
            DialogUi::DestroyFont(ctx->font);
            DialogUi::DestroyFont(ctx->smallFont);
            DialogUi::DestroyFont(ctx->titleFont);
            DialogUi::DestroyFont(ctx->sectionFont);
            DialogUi::DestroyFont(ctx->totalFont);
            delete ctx;
        }
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, 0);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_NOTIFY) {
        LRESULT cdRes = 0;
        if (DialogUi::HandleListCustomDraw(lp, cdRes)) return cdRes;
        auto* nm = (NMHDR*)lp;
        if (nm->code == LVN_GETINFOTIPW && nm->hwndFrom == c->hPlayCountList) {
            auto* tip = (NMLVGETINFOTIPW*)lp;
            if (tip->iItem >= 0 && tip->iItem < (int)c->playCountPaths.size() && tip->pszText && tip->cchTextMax > 0) {
                wcsncpy(tip->pszText, c->playCountPaths[tip->iItem].c_str(), tip->cchTextMax - 1);
                tip->pszText[tip->cchTextMax - 1] = L'\0';
            }
            return 0;
        }
        if (nm->code == DTN_DATETIMECHANGE && (nm->idFrom == IDC_STATS_DATE_START || nm->idFrom == IDC_STATS_DATE_END)) {
            if (c->dtpGuard) return 0;
            SYSTEMTIME st;
            if (SendMessageW(nm->hwndFrom, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) != GDT_VALID) return 0;
            if (nm->idFrom == IDC_STATS_DATE_START) c->calStart = st;
            else c->calEnd = st;
            c->useAllRange = false;
            c->useCalendarRange = true;
            ValidateCustomRange(c, hDlg);
            DialogUi::SelectRadio(RangeRadios(c), c->hRadioCustom);
            RefreshStatsDisplay(c);
            return 0;
        }
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
        if (id == IDC_STATS_REFRESH && code == BN_CLICKED) {
            if (DialogUi::IsChecked(c->hRadioAll)) {
                c->useAllRange = true;
                c->useCalendarRange = false;
            } else if (DialogUi::IsChecked(c->hRadio7)) {
                c->useAllRange = false;
                c->useCalendarRange = false;
                c->rangeDays = 7;
            } else if (DialogUi::IsChecked(c->hRadio30)) {
                c->useAllRange = false;
                c->useCalendarRange = false;
                c->rangeDays = 30;
            } else {
                SYSTEMTIME st;
                if (c->hDtpStart && SendMessageW(c->hDtpStart, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_VALID)
                    c->calStart = st;
                if (c->hDtpEnd && SendMessageW(c->hDtpEnd, DTM_GETSYSTEMTIME, 0, (LPARAM)&st) == GDT_VALID)
                    c->calEnd = st;
                c->useAllRange = false;
                c->useCalendarRange = true;
                ValidateCustomRange(c, hDlg);
            }
            RefreshStatsDisplay(c);
            return 0;
        }
        if (id == IDC_STATS_RADIO_7) {
            DialogUi::SelectRadio(RangeRadios(c), c->hRadio7);
            c->useAllRange = false; c->useCalendarRange = false; c->rangeDays = 7;
            SyncDtpToRange(c); RefreshStatsDisplay(c); return 0;
        }
        if (id == IDC_STATS_RADIO_30) {
            DialogUi::SelectRadio(RangeRadios(c), c->hRadio30);
            c->useAllRange = false; c->useCalendarRange = false; c->rangeDays = 30;
            SyncDtpToRange(c); RefreshStatsDisplay(c); return 0;
        }
        if (id == IDC_STATS_RADIO_CUSTOM) {
            DialogUi::SelectRadio(RangeRadios(c), c->hRadioCustom);
            c->useAllRange = false;
            c->useCalendarRange = true;
            RefreshStatsDisplay(c);
            return 0;
        }
        if (id == IDC_STATS_RADIO_ALL) {
            DialogUi::SelectRadio(RangeRadios(c), c->hRadioAll);
            c->useAllRange = true;
            c->useCalendarRange = false;
            RefreshStatsDisplay(c);
            return 0;
        }
        if (id == IDC_STATS_ANNUAL && code == BN_CLICKED) {
            ShowAnnualReport(c->hInst, hDlg, c->data);
            return 0;
        }
        if (id == IDC_STATS_EXPORT && code == BN_CLICKED) {
            ShowExportStatsDialog(c->hInst, c);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

static constexpr wchar_t STATS_CLASS[] = L"StatsWindow";

void RefreshPlayRankings(HWND owner) {
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM param) -> BOOL {
        wchar_t name[32]{};
        if (GetWindow(window, GW_OWNER) == reinterpret_cast<HWND>(param) &&
            GetClassNameW(window, name, 32) && wcscmp(name, STATS_CLASS) == 0) {
            auto* ctx = reinterpret_cast<StatsDlgCtx*>(GetWindowLongPtrW(window, GWLP_USERDATA));
            if (ctx && ctx->hPlayCountList) RefreshRanking(ctx);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(owner));
}

void ShowStatsWindow(HINSTANCE hInst, HWND owner, const StatsData& data) {
    constexpr int clientW = 780, clientH = 700;

    auto* ctx = new StatsDlgCtx();
    ctx->data = data;
    ctx->hInst = hInst;
    ctx->rangeDays = 30;
    ctx->useCalendarRange = false;
    ctx->useAllRange = false;
    ctx->dtpGuard = false;
    memset(&ctx->calStart, 0, sizeof(SYSTEMTIME));
    memset(&ctx->calEnd, 0, sizeof(SYSTEMTIME));
    ctx->font = DialogUi::CreateFontPx(14);
    ctx->smallFont = DialogUi::CreateFontPx(12);
    ctx->titleFont = DialogUi::CreateFontPx(22, true);
    ctx->sectionFont = DialogUi::CreateFontPx(14, true);
    ctx->totalFont = DialogUi::CreateFontPx(22, true);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = STATS_CLASS;
    spec.title = L"听歌时长统计";
    spec.proc = StatsDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(ctx->font);
        DialogUi::DestroyFont(ctx->smallFont);
        DialogUi::DestroyFont(ctx->titleFont);
        DialogUi::DestroyFont(ctx->sectionFont);
        DialogUi::DestroyFont(ctx->totalFont);
        delete ctx;
        return;
    }
    ctx->hDlg = hDlg;

    auto addLabel = [&](const wchar_t* text, HFONT f, int role, int id = 0) {
        HWND s = CreateWindowExW(0, L"STATIC", text,
                                 WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                 0, 0, 100, 24, hDlg, (HMENU)(INT_PTR)id, hInst, nullptr);
        if (f) SendMessageW(s, WM_SETFONT, (WPARAM)f, TRUE);
        DialogUi::SetTextRole(s, role);
        return s;
    };
    ctx->hTitle = addLabel(L"听歌统计", ctx->titleFont, DialogUi::RolePrimary);
    ctx->hSubTitle = addLabel(L"查看听歌时长统计与常听歌曲，支持导出 CSV / JSON", ctx->smallFont, DialogUi::RoleSecondary);

    ctx->hRadioAll = DialogUi::CreateButton(hDlg, hInst, L"所有", IDC_STATS_RADIO_ALL,
                                            0, 0, 74, 28, DialogUi::KindRadio, ctx->font, 0, false);
    ctx->hRadio7 = DialogUi::CreateButton(hDlg, hInst, L"7天", IDC_STATS_RADIO_7,
                                          0, 0, 74, 28, DialogUi::KindRadio, ctx->font, 0, false);
    ctx->hRadio30 = DialogUi::CreateButton(hDlg, hInst, L"30天", IDC_STATS_RADIO_30,
                                           0, 0, 82, 28, DialogUi::KindRadio, ctx->font, 0, false);
    ctx->hRadioCustom = DialogUi::CreateButton(hDlg, hInst, L"自定义", IDC_STATS_RADIO_CUSTOM,
                                               0, 0, 96, 28, DialogUi::KindRadio, ctx->font, 0, false);
    DialogUi::SetChecked(ctx->hRadio30, true);

    ctx->hLabelStart = addLabel(L"起始", ctx->font, DialogUi::RoleSecondary, IDC_STATS_LABEL_START);
    ctx->hDtpStart = CreateWindowExW(0, DATETIMEPICK_CLASSW, nullptr,
                                     WS_CHILD | WS_VISIBLE | DTS_SHORTDATEFORMAT,
                                     0, 0, 138, 28, hDlg, (HMENU)(INT_PTR)IDC_STATS_DATE_START, hInst, nullptr);
    SendMessageW(ctx->hDtpStart, WM_SETFONT, (WPARAM)ctx->font, TRUE);
    ctx->hLabelEnd = addLabel(L"终止", ctx->font, DialogUi::RoleSecondary, IDC_STATS_LABEL_END);
    ctx->hDtpEnd = CreateWindowExW(0, DATETIMEPICK_CLASSW, nullptr,
                                   WS_CHILD | WS_VISIBLE | DTS_SHORTDATEFORMAT,
                                   0, 0, 138, 28, hDlg, (HMENU)(INT_PTR)IDC_STATS_DATE_END, hInst, nullptr);
    SendMessageW(ctx->hDtpEnd, WM_SETFONT, (WPARAM)ctx->font, TRUE);
    ctx->hRefresh = DialogUi::CreateButton(hDlg, hInst, L"刷新", IDC_STATS_REFRESH,
                                           0, 0, 96, 32, DialogUi::KindPush, ctx->font);

    SyncDtpToRange(ctx);

    ctx->hLabelTotal = addLabel(L"总计", ctx->sectionFont, DialogUi::RolePrimary);
    ctx->hTotalText = addLabel(L"", ctx->totalFont, DialogUi::RoleAccent, IDC_STATS_TOTAL);
    {
        HBRUSH br = nullptr; (void)br;
    }

    auto makeList = [&](const wchar_t* emptyText, const wchar_t* const* cols, const int* widths, int colCount,
                        HWND& out) {
        HWND lv = CreateWindowExW(0, WC_LISTVIEWW, nullptr,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS,
            0, 0, 100, 100, hDlg, nullptr, hInst, nullptr);
        ListView_SetExtendedListViewStyle(lv,
            LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_INFOTIP);
        SendMessageW(lv, WM_SETFONT, (WPARAM)ctx->font, TRUE);
        LVCOLUMNW lc{};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        for (int i = 0; i < colCount; ++i) {
            lc.fmt = LVCFMT_LEFT;
            lc.cx = widths[i];
            lc.pszText = (LPWSTR)cols[i];
            ListView_InsertColumn(lv, i, &lc);
        }
        SetWindowTextW(lv, emptyText);
        DialogUi::AttachListView(lv);
        DialogUi::ApplyListViewTheme(lv);
        out = lv;
    };

    ctx->hLabelDay = addLabel(L"每日详情", ctx->sectionFont, DialogUi::RolePrimary);
    const wchar_t* dayCols[] = {L"日期", L"星期", L"听歌时长"};
    const int dayWidths[] = {140, 80, 150};
    makeList(L"暂无听歌记录", dayCols, dayWidths, 3, ctx->hDayList);

    ctx->hLabelWeek = addLabel(L"每周统计", ctx->sectionFont, DialogUi::RolePrimary);
    const wchar_t* weekCols[] = {L"周", L"日期范围", L"累计时长"};
    const int weekWidths[] = {110, 200, 160};
    makeList(L"暂无每周统计", weekCols, weekWidths, 3, ctx->hWeekList);

    ctx->hLabelPlay = addLabel(L"常听排行", ctx->sectionFont, DialogUi::RolePrimary);
    const wchar_t* playCols[] = {L"#", L"歌曲", L"次数"};
    const int playWidths[] = {50, 300, 90};
    makeList(L"暂无播放排行", playCols, playWidths, 3, ctx->hPlayCountList);

    ctx->hAnnual = DialogUi::CreateButton(hDlg, hInst, L"年度报告", IDC_STATS_ANNUAL,
                                          0, 0, 124, 34, DialogUi::KindPush, ctx->font);
    ctx->hExport = DialogUi::CreateButton(hDlg, hInst, L"导出数据...", IDC_STATS_EXPORT,
                                          0, 0, 124, 34, DialogUi::KindPush, ctx->font,
                                          DialogUi::kFlagPrimary);
    ctx->hClose = DialogUi::CreateButton(hDlg, hInst, L"关闭", IDCANCEL,
                                         0, 0, 96, 34, DialogUi::KindPush, ctx->font);

    RefreshStatsDisplay(ctx);

    RECT cr{};
    GetClientRect(hDlg, &cr);
    InitDialogDpi(hDlg, true);
    LayoutStatsControls(ctx, cr.right, cr.bottom);
    ShowWindow(hDlg, SW_SHOWNA);
}
