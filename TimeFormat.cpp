// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "TimeFormat.h"

#include <cstdio>

std::wstring FormatTime(double seconds) {
    if (seconds < 0) seconds = 0;
    int total = (int)seconds;
    int h = total / 3600;
    int m = (total % 3600) / 60;
    int s = total % 60;
    wchar_t buf[24];
    if (h > 0) swprintf(buf, 24, L"%d:%02d:%02d", h, m, s);
    else       swprintf(buf, 24, L"%02d:%02d", m, s);
    return buf;
}

std::wstring FormatDuration(double seconds) {
    if (seconds <= 0) return L"--:--";
    return FormatTime(seconds);
}
