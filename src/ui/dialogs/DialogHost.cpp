// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "DialogHost.h"
#include "DialogUi.h"
#include <algorithm>

HWND CreateDialogWindow(const DialogWindowSpec& spec) {
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = spec.proc;
    wc.hInstance     = spec.hInst;
    wc.hIcon         = spec.icon ? spec.icon : LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = nullptr;   // 各对话框自绘主题背景, 避免白色闪烁
    wc.lpszClassName = spec.className;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return nullptr;

    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    int availW = work.right - work.left;
    int availH = work.bottom - work.top;
    int winW = spec.width, winH = spec.height;
    if (winW > availW - 8) winW = std::max(200, availW - 8);
    if (winH > availH - 8) winH = std::max(160, availH - 8);
    int x = work.left + (availW - winW) / 2;
    int y = work.top + (availH - winH) / 2;

    HWND hDlg = CreateWindowExW(0, spec.className, spec.title, spec.style,
                                x, y, winW, winH,
                                spec.owner, NULL, spec.hInst, NULL);
    if (!hDlg) return nullptr;

    SetPropW(hDlg, L"MusicPlayerThemedDialog", (HANDLE)1);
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
        if (DialogUi::FilterDialogKey(hDlg, msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (alsoDisable) EnableWindow(alsoDisable, TRUE);
    if (owner) EnableWindow(owner, TRUE);
    if (owner) SetForegroundWindow(owner);
}
