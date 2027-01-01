// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include "UserPlaylistStore.h"

// Session-only. The caller supplies monotonic milliseconds, including system sleep.
class SleepTimer {
public:
    static constexpr unsigned MaxMinutes = 1440;
    static unsigned ParseMinutes(std::wstring_view text) {
        unsigned minutes = 0;
        for (wchar_t c : text) {
            if (c < L'0' || c > L'9') return 0;
            minutes = minutes * 10 + unsigned(c - L'0');
            if (minutes > MaxMinutes) return 0;
        }
        return minutes;
    }
    bool Start(unsigned minutes, uint64_t now) {
        if (!minutes || minutes > MaxMinutes) return false;
        started = now;
        duration = minutes * 60000u;
        return true;
    }
    void StopAfter(const std::wstring& path) {
        if (path.empty()) return;
        track = path;
    }
    const std::wstring& Target() const { return track; }
    void ClearTrack() { track.clear(); }
    bool Matches(const std::wstring& path) const {
        return AfterTrack() && !path.empty() && SamePath(track, path);
    }
    void Cancel() { duration = 0; track.clear(); }
    bool AfterTrack() const { return !track.empty(); }
    bool Counting() const { return duration != 0; }
    unsigned Remaining(uint64_t now) const {
        const auto elapsed = now - started;
        return elapsed >= duration ? 0 : duration - unsigned(elapsed);
    }
    bool Consume(uint64_t now, const std::wstring& ended = {}) {
        if (!Matches(ended) && !(Counting() && !Remaining(now))) return false;
        Cancel();
        return true;
    }
private:
    std::wstring track;
    uint64_t started = 0;
    unsigned duration = 0;
};
