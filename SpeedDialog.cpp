// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Dialogs.h"
#include "DialogHost.h"

#include <windows.h>
#include <cstdlib>

namespace {

constexpr int IDC_SPEED_EDIT = 500;

LRESULT CALLBACK SpeedInputDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) {
            wchar_t buf[16];
            GetWindowTextW(GetDlgItem(hDlg, IDC_SPEED_EDIT), buf, 16);
            double val = _wtof(buf);
            if (val < 0.1 || val > 10.0) {
                MessageBoxW(hDlg, L"请输入 0.1 ~ 10.0 之间的数值", L"无效输入",
                            MB_OK | MB_ICONWARNING);
                return 0;
            }
            double* result = (double*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
            if (result) *result = val;
            DestroyWindow(hDlg);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

}  // namespace

double ShowSpeedInputDialog(HINSTANCE hInst, HWND owner, double current) {
    const wchar_t DLG_CLASS[] = L"SpeedInputDlg";
    constexpr int dlgW = 280, dlgH = 140;

    double result = -1.0;
    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = L"自定义倍速";
    spec.proc = SpeedInputDlgProc;
    spec.width = dlgW;
    spec.height = dlgH;
    spec.context = &result;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) return -1.0;

    CreateWindowExW(0, L"STATIC", L"输入倍速 (0.1 ~ 10.0):",
        WS_CHILD | WS_VISIBLE, 15, 15, 250, 20, hDlg, NULL, hInst, NULL);
    wchar_t cur[16];
    swprintf(cur, 16, L"%.2g", current);
    CreateWindowExW(0, L"EDIT", cur,
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_CENTER,
        15, 40, 250, 26, hDlg, (HMENU)IDC_SPEED_EDIT, hInst, NULL);
    SendMessageW(GetDlgItem(hDlg, IDC_SPEED_EDIT), EM_SETLIMITTEXT, 6, 0);

    CreateWindowExW(0, L"BUTTON", L"确定",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        dlgW / 2 - 95, 80, 80, 28, hDlg, (HMENU)IDOK, hInst, NULL);
    CreateWindowExW(0, L"BUTTON", L"取消",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        dlgW / 2 + 15, 80, 80, 28, hDlg, (HMENU)IDCANCEL, hInst, NULL);

    RunModalDialog(hDlg, owner);
    UnregisterDialogClass(hInst, DLG_CLASS);
    return result;
}
