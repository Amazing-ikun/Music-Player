// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <ctime>
#include <string>
#include <vector>
#include <cstdint>

class ListeningHistory;
class PlayHistory;

struct ReportCoverage {
    std::string listeningHistoryReliableSince, validPlayReliableSince;
    bool inferred = false, unsaved = false;
};

struct AnnualReport {
    struct Day {
        std::string date;
        int month, day, weekday; // Monday = 0
        enum State { Outside, Future, Empty, Recorded, Invalid } state;
        double seconds = 0;
    };
    struct Song {
        std::wstring path;
        int64_t count = 0;
        int days = 0;
    };
    struct Month {
        double seconds = 0;
        bool covered = false;
        std::wstring favorite;
    };
    int year = 0, active = 0, longest = 0, current = 0, elapsed = 0;
    int peak = -1, bestMonth = -1, excluded = 0;
    bool fullTime = false, fullPlays = false, ongoing = false, tied = false;
    bool timeError = false, playError = false, partial = false;
    std::string from, until, today, playFrom;
    std::wstring timestamp;
    double seconds = 0;
    int64_t plays = 0;
    size_t distinct = 0;
    std::vector<int> years;
    std::vector<Day> days;
    std::array<Month,12> months{};
    std::vector<Song> top;
    double Average() const { return active ? seconds / active : 0; }
    double Percent() const { return elapsed ? active * 100.0 / elapsed : 0; }
    static bool ValidDate(const std::string& key);
    static ReportCoverage InitCoverage(const ListeningHistory&, const PlayHistory&,
                                       const std::wstring& file, time_t now);
    // Synchronous on the UI thread. No message pumping or file access.
    static AnnualReport Build(const ListeningHistory&, const PlayHistory&,
                              const ReportCoverage&, int year, time_t now);
};
