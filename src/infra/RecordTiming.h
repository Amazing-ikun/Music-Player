// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <chrono>

// UI-thread only. Attribute elapsed time to the innermost active scope.
class RecordTiming {
    using Clock = std::chrono::steady_clock;
public:
    static bool GdiButtons();
    static bool WarmEnabled();
    static void Lifecycle(const wchar_t* event, double ms);
    enum class TextTarget { Back, Translate, Heading, Count };
    enum class Part { Family, Font, Format, Brush, Draw, Count };
private:
    struct TextStats {
        unsigned calls = 0, gdiCalls = 0;
        double us[static_cast<int>(Part::Count)]{};
        double firstDrawUs = 0, titleUs = 0, artistUs = 0;
    } textStats[static_cast<int>(TextTarget::Count)];
public:
    // Nested detail only. Keep the exclusive RC.2 stages unchanged.
    class TextTimer {
        TextStats* stats = nullptr;
        Clock::time_point last;
    public:
        explicit TextTimer(TextTarget target) {
            if (!active) return;
            stats = &active->textStats[static_cast<int>(target)];
            ++stats->calls;
            last = Clock::now();
        }
        void FinishHeading(bool artist) {
            if (!stats) return;
            const auto before = last;
            Finish(Part::Draw);
            const double us = std::chrono::duration<double, std::micro>(last - before).count();
            if (artist) stats->artistUs += us;
            else stats->titleUs += us;
        }
        void MarkGdi() { if (stats) ++stats->gdiCalls; }
        void Finish(Part part) {
            if (!stats) return;
            const auto now = Clock::now();
            const double us = std::chrono::duration<double, std::micro>(now - last).count();
            stats->us[static_cast<int>(part)] += us;
            if (part == Part::Draw && stats->calls == 1) stats->firstDrawUs += us;
            last = now;
        }
    };
    enum Stage { other, lyrics, layout, geometry, buffer, staticPage, font, title,
                 lyricDraw, record, symbol, barBackground, wallpaper, bottomBar,
                 redraw, paint, focus, moves, pageLayout, activate, disc, background, count };
    RecordTiming(bool entering, bool wallpaperEnabled);
    ~RecordTiming();
    RecordTiming(const RecordTiming&) = delete;
    RecordTiming& operator=(const RecordTiming&) = delete;
    class Scope {
        RecordTiming* trace = active;
        Stage previous = other;
    public:
        explicit Scope(Stage stage) {
            if (trace) previous = trace->Switch(stage);
        }
        ~Scope() { if (trace) trace->Switch(previous); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };
private:
    inline static thread_local RecordTiming* active = nullptr;
    Stage Switch(Stage next) {
        const auto now = Clock::now();
        elapsed[current] += std::chrono::duration<double,std::milli>(now - last).count();
        last = now;
        Stage old = current;
        current = next;
        return old;
    }
    Stage current = other;
    Clock::time_point last, start;
    double elapsed[count]{};
    DWORD faults = 0;
    bool faultsValid = false;
    IO_COUNTERS io{};
    unsigned long long cpu = 0;
    bool entering, wallpaperEnabled, ioValid = false, cpuValid = false;
};
