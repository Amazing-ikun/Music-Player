// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>

// Layout constants are in 96-DPI units. Convert edges, not cumulative widths.
struct UiDpi {
    int value;
    explicit UiDpi(int dpi) : value(dpi > 0 ? dpi : 96) {}
    static UiDpi For(HWND window = nullptr) {
        using WindowDpi = UINT (WINAPI*)(HWND);
        using SystemDpi = UINT (WINAPI*)();
        static auto getWindow = reinterpret_cast<WindowDpi>(GetProcAddress(GetModuleHandleW(L"user32"), "GetDpiForWindow"));
        static auto getSystem = reinterpret_cast<SystemDpi>(GetProcAddress(GetModuleHandleW(L"user32"), "GetDpiForSystem"));
        UINT dpi = window && getWindow ? getWindow(window) : 0;
        if (!dpi && getSystem) dpi = getSystem();
        if (!dpi) {
            HDC dc = GetDC(nullptr);
            dpi = GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(nullptr, dc);
        }
        return UiDpi((int)dpi);
    }
    int operator()(int dip) const { return MulDiv(dip, value, 96); }
    int logical(int px) const { return MulDiv(px, 96, value); }
    RECT rect(RECT r) const { return {(*this)(r.left), (*this)(r.top), (*this)(r.right), (*this)(r.bottom)}; }
};
