// SPDX-License-Identifier: GPL-3.0-only
#include "AnnualReport.h"
#include "ListeningHistory.h"
#include "TextFile.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

namespace {
using namespace std::chrono;

std::string Key(int y, int m, int d) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
    return buf;
}

// Local civil days can be shorter or longer than 24 hours.
double DayLimit(int y, int m, int d, bool today, time_t now) {
    auto midnight = [&](int day) {
        std::tm t{};
        t.tm_year = y - 1900;
        t.tm_mon = m - 1;
        t.tm_mday = day;
        t.tm_isdst = -1;
        return std::mktime(&t);
    };
    auto start = midnight(d), end = today ? now : midnight(d + 1);
    if (start < 0 || end < start) return std::numeric_limits<double>::infinity();
    return std::difftime(end, start) + (today ? 1.0 : 0.000001);
}
}

bool AnnualReport::ValidDate(const std::string& s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9')) return false;
    int y, m, d;
    return std::sscanf(s.c_str(), "%d-%d-%d", &y, &m, &d) == 3 && y >= 1970 &&
           (std::chrono::year{y}/m/d).ok();
}

ReportCoverage AnnualReport::InitCoverage(const ListeningHistory& h, const PlayHistory& p,
                                          const std::wstring& file, time_t now) {
    auto today = ListeningHistory::DateOfTime(now);
    bool failed = false;
    auto lines = ReadLinesAuto(file, &failed);
    if (lines.size() == 3) {
        auto a = WideToUtf8(lines[0]), b = WideToUtf8(lines[1]);
        if (ValidDate(a) && ValidDate(b) && a <= today && b <= today &&
            a >= "2026-08-18" && (lines[2] == L"inferred" || lines[2] == L"installed"))
            return {a,b,lines[2] == L"inferred",false};
    }
    // Old files have no upgrade timestamp. Do not count the pre-fix period.
    ReportCoverage c{today,today};
    for (const auto& [date, seconds] : h.m_daily) {
        if (!ValidDate(date) || date > today || !(seconds > 0)) continue;
        c.listeningHistoryReliableSince = (std::max)(date, std::string("2026-08-18"));
        c.inferred = true;
        break;
    }
    if (!p.m_daily.empty() && p.m_daily.begin()->first <= today) {
        c.validPlayReliableSince = p.m_daily.begin()->first;
        c.inferred = true;
    }
    // Never replace an unreadable file with guessed dates.
    c.unsaved = failed || !lines.empty() || h.readFailed || p.readFailed ||
        !WriteAtomicFile(file, c.listeningHistoryReliableSince + "\n" +
            c.validPlayReliableSince + (c.inferred ? "\ninferred\n" : "\ninstalled\n"));
    return c;
}

AnnualReport AnnualReport::Build(const ListeningHistory& h, const PlayHistory& p,
                                 const ReportCoverage& c, int selected, time_t now) {
    AnnualReport r;
    const auto clock = *std::localtime(&now);
    const int thisYear = clock.tm_year + 1900;
    r.today = Key(thisYear, clock.tm_mon+1, clock.tm_mday);
    wchar_t stamp[32];
    std::wcsftime(stamp, 32, L"%Y-%m-%d %H:%M:%S", &clock);
    r.timestamp = stamp;
    std::set<int, std::greater<int>> years{thisYear};
    auto collect = [&](const auto& entries, const std::string& since) {
        for (auto it = entries.lower_bound(since); it != entries.end() && it->first <= r.today; ++it)
            if (ValidDate(it->first)) years.insert(std::stoi(it->first));
    };
    collect(h.m_daily, c.listeningHistoryReliableSince);
    collect(p.m_daily, c.validPlayReliableSince);
    r.years.assign(years.begin(), years.end());
    r.year = selected >= 1970 && selected <= thisYear ? selected : thisYear;
    r.ongoing = r.year == thisYear;
    const auto first = Key(r.year,1,1);
    r.until = r.ongoing ? r.today : Key(r.year,12,31);
    r.from = (std::max)(first,c.listeningHistoryReliableSince);
    r.playFrom = (std::max)(first,c.validPlayReliableSince);
    r.timeError = h.readFailed;
    r.playError = p.readFailed;
    r.partial = h.malformed || p.malformed;
    r.fullTime = r.from == first && !r.timeError;
    r.fullPlays = r.playFrom == first && !r.playError;
    const auto y = std::chrono::year{r.year};
    for (sys_days cursor{y/1/1}; cursor <= sys_days{y/12/31}; cursor += std::chrono::days{1}) {
        year_month_day date{cursor};
        int m = unsigned(date.month()), d = unsigned(date.day());
        auto key = Key(r.year,m,d);
        auto& day = r.days.emplace_back(Day{key,m,d,int(weekday{cursor}.iso_encoding())-1,Day::Outside});
        if (key > r.until) { day.state = Day::Future; continue; }
        ++r.elapsed;
        if (key < r.from || r.timeError) continue;
        auto& month = r.months[m-1];
        month.covered = true;
        auto found = h.m_daily.find(key);
        double value = found == h.m_daily.end() ? 0 : found->second;
        if (h.invalidDays.contains(key) || !std::isfinite(value) || value < 0 ||
            (value > 0 && value > DayLimit(r.year,m,d,key == r.today,now))) {
            ++r.excluded;
            day.state = Day::Invalid;
            r.current = 0;
        } else if (value == 0) {
            day.state = Day::Empty;
            r.current = 0;
        } else {
            day.state = Day::Recorded;
            day.seconds = value;
            r.seconds += value;
            month.seconds += value;
            ++r.active;
            r.longest = (std::max)(r.longest,++r.current);
            if (r.peak < 0 || r.days[r.peak].seconds < value) r.peak = int(r.days.size())-1;
        }
    }
    for (int i=0; i<12; ++i)
        if (r.months[i].seconds > 0 && (r.bestMonth < 0 ||
            r.months[i].seconds > r.months[r.bestMonth].seconds)) r.bestMonth = i;

    if (r.playError || r.playFrom > r.until) return r;
    struct Total { int64_t count = 0; int days = 0; };
    std::map<std::wstring,Total> songs;
    std::map<std::wstring,int64_t> monthly;
    int lastMonth = 0;
    int64_t highest = 0;
    for (auto it = p.m_daily.lower_bound(r.playFrom); it != p.m_daily.end() && it->first <= r.until; ++it) {
        int m = std::stoi(it->first.substr(5,2));
        if (m != lastMonth) {
            monthly.clear();
            highest = 0;
            lastMonth = m;
        }
        for (const auto& [path,n] : it->second) {
            if (n > INT64_MAX - r.plays) {
                r.playError = true;
                r.fullPlays = false;
                r.plays = 0;
                return r;
            }
            r.plays += n;
            auto& s = songs[path];
            s.count += n;
            ++s.days;
            auto count = (monthly[path] += n);
            auto& winner = r.months[m-1].favorite;
            if (count > highest || (count == highest && path < winner)) {
                highest = count;
                winner = path;
            }
        }
    }
    r.distinct = songs.size();
    for (const auto& [path,s] : songs) {
        auto at = std::find_if(r.top.begin(),r.top.end(),[&](const Song& a){return s.count > a.count;});
        if (at == r.top.end() && r.top.size() == 10) continue;
        r.top.insert(at,{path,s.count,s.days});
        if (r.top.size() > 10) r.top.pop_back();
    }
    r.tied = r.top.size() > 1 && r.top[0].count == r.top[1].count;
    return r;
}
