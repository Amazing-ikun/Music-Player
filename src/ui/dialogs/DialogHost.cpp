// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "DialogHost.h"

HWND CreateDialogWindow(const DialogWindowSpec& spec) {
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = spec.proc;
    wc.hInstance     = spec.hInst;
    wc.hIcon         = spec.icon ? spec.icon : LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = spec.className;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return nullptr;

    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int x = (sw - spec.width) / 2;
    int y = (sh - spec.height) / 2;

    HWND hDlg = CreateWindowExW(0, spec.className, spec.title, spec.style,
                                x, y, spec.width, spec.height,
                                spec.owner, NULL, spec.hInst, NULL);
    if (!hDlg) return nullptr;

    if (spec.context)
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, (LONG_PTR)spec.context);
    return hDlg;
}

void UnregisterDialogClass(HINSTANCE hInst, const wchar_t* className) {
    UnregisterClassW(className, hInst);
}

void RunModalDialog(HWND hDlg, HWND owner, HWND alsoDisable,
                    DialogMsgFilter filter) {
    if (owner) EnableWindow(owner, FALSE);
    if (alsoDisable) EnableWindow(alsoDisable, FALSE);

    MSG msg;
    while (IsWindow(hDlg) && GetMessageW(&msg, NULL, 0, 0)) {
        if (filter && filter(hDlg, msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (alsoDisable) EnableWindow(alsoDisable, TRUE);
    if (owner) EnableWindow(owner, TRUE);
    if (owner) SetForegroundWindow(owner);
}
