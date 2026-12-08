// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Dialogs.h"
#include "DialogHost.h"
#include "Settings.h"

#include <windows.h>
#include <cstdlib>
#include <string>

namespace {

constexpr int IDC_LYRICS_FIRST_COLOR = 501;
constexpr int IDC_LYRICS_FIRST_SIZE  = 502;
constexpr int IDC_LYRICS_NEXT_COLOR  = 503;
constexpr int IDC_LYRICS_NEXT_SIZE   = 504;

struct LyricsResult {
    bool ok;
    LyricsStyle style;
};

LRESULT CALLBACK LyricsSettingsDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) {
            LyricsResult* r = (LyricsResult*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
            if (r) {
                wchar_t colorBuf[64];
                GetWindowTextW(GetDlgItem(hDlg, IDC_LYRICS_FIRST_COLOR), colorBuf, 64);
                COLORREF color;
                if (!ParseColor(colorBuf, color)) {
                    MessageBoxW(hDlg, L"首行颜色格式无效，请输入 #RRGGBB 或 R,G,B",
                                L"无效输入", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                wchar_t nextBuf[64];
                GetWindowTextW(GetDlgItem(hDlg, IDC_LYRICS_NEXT_COLOR), nextBuf, 64);
                COLORREF nextColor;
                if (!ParseColor(nextBuf, nextColor)) {
                    MessageBoxW(hDlg, L"次行颜色格式无效，请输入 #RRGGBB 或 R,G,B",
                                L"无效输入", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                wchar_t sizeBuf[16];
                GetWindowTextW(GetDlgItem(hDlg, IDC_LYRICS_FIRST_SIZE), sizeBuf, 16);
                int fontSize = _wtoi(sizeBuf);
                if (fontSize < 12 || fontSize > 72) {
                    MessageBoxW(hDlg, L"首行字号需在 12 ~ 72 之间", L"无效输入",
                                MB_OK | MB_ICONWARNING);
                    return 0;
                }
                wchar_t sizeBuf2[16];
                GetWindowTextW(GetDlgItem(hDlg, IDC_LYRICS_NEXT_SIZE), sizeBuf2, 16);
                int secondFontSize = _wtoi(sizeBuf2);
                if (secondFontSize < 12 || secondFontSize > 72) {
                    MessageBoxW(hDlg, L"次行字号需在 12 ~ 72 之间", L"无效输入",
                                MB_OK | MB_ICONWARNING);
                    return 0;
                }
                r->style.firstColor = color;
                r->style.secondColor = nextColor;
                r->style.firstFontSize = fontSize;
                r->style.secondFontSize = secondFontSize;
                r->ok = true;
            }
            DestroyWindow(hDlg);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

}  // namespace

bool ShowLyricsSettingsDialog(HINSTANCE hInst, HWND owner, LyricsStyle& style) {
    const wchar_t DLG_CLASS[] = L"LyricsSettingsDlg";
    constexpr int dlgW = 400, dlgH = 270;

    LyricsResult result = { false, style };
    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = L"歌词设置";
    spec.proc = LyricsSettingsDlgProc;
    spec.width = dlgW;
    spec.height = dlgH;
    spec.context = &result;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) return false;

    CreateWindowExW(0, L"STATIC", L"颜色格式: #RRGGBB 或 R,G,B",
        WS_CHILD | WS_VISIBLE, 15, 12, 370, 18, hDlg, NULL, hInst, NULL);

    CreateWindowExW(0, L"STATIC", L"首行颜色:",
        WS_CHILD | WS_VISIBLE, 15, 42, 150, 18, hDlg, NULL, hInst, NULL);
    std::wstring hexCur = ColorToHex(style.firstColor);
    CreateWindowExW(0, L"EDIT", hexCur.c_str(),
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER,
        165, 40, 220, 26, hDlg, (HMENU)IDC_LYRICS_FIRST_COLOR, hInst, NULL);

    CreateWindowExW(0, L"STATIC", L"次行颜色:",
        WS_CHILD | WS_VISIBLE, 15, 76, 150, 18, hDlg, NULL, hInst, NULL);
    std::wstring hexNext = ColorToHex(style.secondColor);
    CreateWindowExW(0, L"EDIT", hexNext.c_str(),
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER,
        165, 74, 220, 26, hDlg, (HMENU)IDC_LYRICS_NEXT_COLOR, hInst, NULL);

    CreateWindowExW(0, L"STATIC", L"首行字号 (12 ~ 72):",
        WS_CHILD | WS_VISIBLE, 15, 110, 150, 18, hDlg, NULL, hInst, NULL);
    wchar_t szBuf[16];
    swprintf(szBuf, 16, L"%d", style.firstFontSize);
    CreateWindowExW(0, L"EDIT", szBuf,
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER,
        165, 108, 220, 26, hDlg, (HMENU)IDC_LYRICS_FIRST_SIZE, hInst, NULL);

    CreateWindowExW(0, L"STATIC", L"次行字号 (12 ~ 72):",
        WS_CHILD | WS_VISIBLE, 15, 144, 150, 18, hDlg, NULL, hInst, NULL);
    wchar_t szBuf2[16];
    swprintf(szBuf2, 16, L"%d", style.secondFontSize);
    CreateWindowExW(0, L"EDIT", szBuf2,
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER,
        165, 142, 220, 26, hDlg, (HMENU)IDC_LYRICS_NEXT_SIZE, hInst, NULL);

    CreateWindowExW(0, L"BUTTON", L"确定",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dlgW / 2 - 95, 184, 80, 28, hDlg, (HMENU)IDOK, hInst, NULL);
    CreateWindowExW(0, L"BUTTON", L"取消",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        dlgW / 2 + 15, 184, 80, 28, hDlg, (HMENU)IDCANCEL, hInst, NULL);

    RunModalDialog(hDlg, owner);
    UnregisterDialogClass(hInst, DLG_CLASS);
    if (result.ok) style = result.style;
    return result.ok;
}
