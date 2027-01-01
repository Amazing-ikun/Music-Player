// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <chrono>

class ResourceMonitor {
public:
    using Clock = std::chrono::steady_clock;
    struct Metric {
        unsigned count = 0;
        double totalMs = 0;
        void Add(Clock::time_point start) {
            ++count;
            totalMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
    };
    Metric enter, leave, wallpaper, artwork;
    bool Enabled() const;
    void Sample(const wchar_t* event, int songs, bool m4a, bool record, HBITMAP cover);
private:
    Clock::time_point previous{};
    ULONGLONG cpuTicks = 0;
};
