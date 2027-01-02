// SPDX-License-Identifier: GPL-3.0-only
#include "ListeningHistory.h"
#include "AnnualReport.h"
#include "TextFile.h"
#include <chrono>
#include <charconv>
#include <cmath>
#include <climits>
#include <ctime>
#include <cstdio>
#include <vector>
#include <algorithm>
#include <windows.h>

void PlayHistory::Load(const std::wstring& file, Counts legacy) {
    m_file = file;
    m_legacy = std::move(legacy);
    m_daily.clear();
    m_current.clear();
    m_dirty = false;
    malformed = false;
    for (const auto& line : ReadLinesAuto(file, &readFailed)) {
        // YYYY-MM-DD<TAB>count<TAB>path. Windows paths may contain '='.
        if (line.size() < 14 || line[10] != L'\t') { malformed = true; continue; }
        auto sep = line.find(L'\t', 11);
        if (sep == std::wstring::npos || sep + 1 == line.size()) { malformed = true; continue; }
        auto date = WideToUtf8(line.substr(0, 10));
        if (!AnnualReport::ValidDate(date)) { malformed = true; continue; }
        auto digits = WideToUtf8(line.substr(11, sep - 11));
        int count = 0;
        auto end = digits.data() + digits.size();
        auto parsed = std::from_chars(digits.data(), end, count);
        if (parsed.ec == std::errc{} && parsed.ptr == end && count > 0)
            m_daily[date][line.substr(sep + 1)] = count;
        else malformed = true;
    }
}

std::map<std::wstring, double> PlayHistory::ShuffleWeights(time_t now) const {
    // Valid plays are recorded by local calendar day, not by timestamp.
    const auto today = ListeningHistory::DateOfTime(now);
    const auto week = ListeningHistory::DateOfTime(now - 7 * 86400);
    const auto month = ListeningHistory::DateOfTime(now - 30 * 86400);
    std::map<std::wstring, double> totals, recency;
    for (const auto& [path, count] : m_legacy)
        if (count > 0) totals[path] = count;
    for (const auto& [day, songs] : m_daily) {
        for (const auto& [path, count] : songs) {
            totals[path] += count;
            recency[path] = day >= today ? 4 : day >= week ? 2 : day >= month ? 1.25 : 1;
        }
    }
    for (auto& [path, count] : totals)
        count = 1.0 / (std::sqrt(1 + count) * (std::max)(1.0, recency[path]));
    return totals;
}

bool PlayHistory::Save() {
    if (!m_dirty) return true;
    std::string bytes;
    for (const auto& [date, songs] : m_daily)
        for (const auto& [path, count] : songs)
            bytes += date + "\t" + std::to_string(count) + "\t" + WideToUtf8(path) + "\n";
    if (!WriteAtomicFile(m_file, bytes)) return false;
    m_dirty = false;
    return true;
}

void PlayHistory::Begin(const std::wstring& path, double length, double rendered) {
    m_current = length > 0 && std::isfinite(length) ? path : L"";
    m_threshold = rendered + (std::min)(length * 0.60, 300.0);
}

bool PlayHistory::Update(double rendered, time_t now) {
    // Tolerate sub-microsecond rounding of successive audio buffers.
    if (m_current.empty() || !(rendered + 1e-7 >= m_threshold)) return false;
    auto& count = m_daily[ListeningHistory::DateOfTime(now)][m_current];
    if (count < INT_MAX) ++count;
    m_current.clear(); // One credit per load, including each repeat.
    m_dirty = true;
    return true;
}

std::vector<std::pair<std::wstring, int>> PlayHistory::TopSongs(
    const std::string& from, const std::string& to, bool all, bool* includesLegacy) const {
    Counts totals;
    if (all) totals = m_legacy;
    for (auto it = all ? m_daily.begin() : m_daily.lower_bound(from);
         it != m_daily.end() && (all || it->first <= to); ++it) {
        for (const auto& [path, count] : it->second) {
            auto& total = totals[path];
            total += (std::min)(count, INT_MAX - total);
        }
    }
    std::vector<std::pair<std::wstring, int>> result(totals.begin(), totals.end());
    const auto limit = (std::min)(result.size(), size_t{20});
    std::partial_sort(result.begin(), result.begin() + limit, result.end(),
        [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
    result.resize(limit);
    if (includesLegacy) {
        *includesLegacy = all && std::any_of(result.begin(), result.end(), [&](const auto& song) {
            auto it = m_legacy.find(song.first);
            return it != m_legacy.end() && it->second > 0;
        });
    }
    return result;
}

// ---- helpers ----

static bool IsLeap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int DaysInMonth(int y, int m) {
    static const int d[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 2 && IsLeap(y)) return 29;
    return d[m - 1];
}

// Parse "YYYY-MM-DD" using strtol. Returns false on parse failure.
static bool ParseDate(const std::string& s, int& y, int& m, int& d) {
    const char* p = s.c_str();
    char* end = nullptr;
    y = static_cast<int>(strtol(p, &end, 10));
    if (end == p || *end != '-') return false;
    p = end + 1;
    m = static_cast<int>(strtol(p, &end, 10));
    if (end == p || *end != '-') return false;
    p = end + 1;
    d = static_cast<int>(strtol(p, &end, 10));
    return end != p;
}

// Convert YYYY-MM-DD to days since epoch (for date arithmetic)
static int DateToDays(const std::string& date) {
    int y = 1970, m = 1, d = 1;
    ParseDate(date, y, m, d);
    int total = 0;
    for (int Y = 1970; Y < y; Y++)
        total += IsLeap(Y) ? 366 : 365;
    for (int M = 1; M < m; M++)
        total += DaysInMonth(y, M);
    total += d - 1;
    return total;
}

static std::string DaysToDate(int days) {
    int y = 1970;
    while (true) {
        int yd = IsLeap(y) ? 366 : 365;
        if (days < yd) break;
        days -= yd;
        y++;
    }
    int m = 1;
    while (true) {
        int md = DaysInMonth(y, m);
        if (days < md) break;
        days -= md;
        m++;
    }
    int d = days + 1;
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
    return buf;
}

// ---- ListeningHistory ----

ListeningHistory::ListeningHistory() {}

ListeningHistory::~ListeningHistory() {
    if (m_dirty && !m_filePath.empty())
        Save(m_filePath);
}

void ListeningHistory::AddSession(double seconds, time_t startTime) {
    if (seconds <= 0) return;

    time_t endTime = startTime + (time_t)seconds;
    std::string startDate = DateOfTime(startTime);
    std::string endDate = DateOfTime(endTime);

    if (startDate == endDate) {
        m_daily[startDate] += seconds;
        m_dirty = true;
        return;
    }

    // 跨午夜: 按下一个本地午夜切分, 分别计入前后两天
    struct tm* st = localtime(&startTime);
    double intoDay = st->tm_hour * 3600.0 + st->tm_min * 60.0 + st->tm_sec;
    double untilMidnight = 86400.0 - intoDay;

    double before = (seconds < untilMidnight) ? seconds : untilMidnight;
    m_daily[startDate] += before;
    double after = seconds - before;
    if (after > 0)
        m_daily[endDate] += after;

    m_dirty = true;
}

void ListeningHistory::Load(const std::wstring& filePath) {
    m_filePath = filePath;
    m_daily.clear();
    invalidDays.clear();
    malformed = false;
    for (const std::wstring& line : ReadLinesAuto(filePath, &readFailed)) {
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos || eq == 0) { malformed = true; continue; }
        std::string date = WideToUtf8(line.substr(0, eq));
        const auto* start = line.c_str() + eq + 1;
        wchar_t* end = nullptr;
        const double value = wcstod(start, &end);
        if (!AnnualReport::ValidDate(date)) malformed = true;
        else if (start == end || *end || !std::isfinite(value) || value < 0)
            invalidDays.insert(date);
        m_daily[date] += value; // Preserve the existing statistics and save semantics.
    }
    m_dirty = false;
}

void ListeningHistory::Save(const std::wstring& filePath) {
    if (!m_dirty && filePath == m_filePath) return;
    std::wstring text;
    for (const auto& entry : m_daily) {
        if (entry.second <= 0) continue;
        text += Utf8ToWide(entry.first) + L"=" +
            std::to_wstring(entry.second) + L"\n";
    }
    WriteTextUtf8(filePath, text);
    m_dirty = false;
}

std::vector<ListenRecord> ListeningHistory::GetDailyRecords(
    const std::string& fromDate, const std::string& toDate) const
{
    std::vector<ListenRecord> result;
    int start = DateToDays(fromDate);
    int end = DateToDays(toDate);
    for (int d = start; d <= end; d++) {
        std::string key = DaysToDate(d);
        auto it = m_daily.find(key);
        double secs = (it != m_daily.end()) ? it->second : 0.0;
        if (secs <= 0) continue;
        int y, m, day;
        KeyToDate(key, y, m, day);
        ListenRecord rec;
        wchar_t buf[16];
        swprintf(buf, 16, L"%hs", key.c_str());
        rec.date = buf;
        rec.weekday = GetWeekday(y, m, day);
        rec.seconds = secs;
        result.push_back(rec);
    }
    return result;
}

double ListeningHistory::GetTotalSeconds(const std::string& fromDate,
                                          const std::string& toDate) const
{
    double total = 0;
    int start = DateToDays(fromDate);
    int end = DateToDays(toDate);
    for (int d = start; d <= end; d++) {
        std::string key = DaysToDate(d);
        auto it = m_daily.find(key);
        if (it != m_daily.end())
            total += it->second;
    }
    return total;
}

std::vector<WeekSummary> ListeningHistory::GetWeeklySummaries(
    const std::string& fromDate, const std::string& toDate) const
{
    // Group days into Mon-Sun weeks
    std::map<std::string, double> weekly; // Monday date -> total seconds

    int start = DateToDays(fromDate);
    int end = DateToDays(toDate);
    for (int d = start; d <= end; d++) {
        std::string key = DaysToDate(d);
        auto it = m_daily.find(key);
        if (it == m_daily.end() || it->second <= 0) continue;
        std::string mon = GetMonday(key);
        weekly[mon] += it->second;
    }

    std::vector<WeekSummary> result;
    for (const auto& entry : weekly) {
        std::string mon = entry.first;
        std::string sun = GetSunday(mon);

        int y1, m1, d1;
        KeyToDate(mon, y1, m1, d1);
        int weekNum = GetISOWeek(y1, m1, d1);

        int y2, m2, d2;
        KeyToDate(sun, y2, m2, d2);

        WeekSummary ws;
        wchar_t wlabel[64];
        swprintf(wlabel, 64, L"第%d周", weekNum);
        ws.label = wlabel;
        wchar_t wrange[64];
        swprintf(wrange, 64, L"%02d/%02d-%02d/%02d", m1, d1, m2, d2);
        ws.dateRange = wrange;
        ws.seconds = entry.second;
        result.push_back(ws);
    }
    return result;
}

double ListeningHistory::GetTodaySeconds() const {
    std::string today = GetToday();
    auto it = m_daily.find(today);
    return (it != m_daily.end()) ? it->second : 0.0;
}

std::string ListeningHistory::GetEarliestDate() const {
    return m_daily.empty() ? std::string() : m_daily.begin()->first;
}

void ListeningHistory::Clear() {
    invalidDays.clear();
    malformed = readFailed = false;
    m_daily.clear();
    m_dirty = true;
}

// ---- internal statics ----

std::string ListeningHistory::DateOfTime(time_t t) {
    struct tm* lt = localtime(&t);
    return DateToKey(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
}

std::string ListeningHistory::GetToday() {
    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    return DateToKey(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
}

std::string ListeningHistory::DateToKey(int year, int month, int day) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
    return buf;
}

void ListeningHistory::KeyToDate(const std::string& key, int& year, int& month, int& day) {
    year = 1970; month = 1; day = 1;
    ParseDate(key, year, month, day);
}

std::wstring ListeningHistory::GetWeekday(int year, int month, int day) {
    struct tm t = {};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_isdst = -1;
    mktime(&t);
    static const wchar_t* names[] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    return names[t.tm_wday % 7];
}

int ListeningHistory::GetISOWeek(int y, int m, int d) {
    using namespace std::chrono;
    // ISO weeks belong to the year of their Thursday, including at New Year.
    const sys_days date{year{y} / m / d};
    const auto thursday = date + days{4 - static_cast<int>(weekday{date}.iso_encoding())};
    const sys_days jan1{year_month_day{thursday}.year() / January / 1};
    return 1 + static_cast<int>((thursday - jan1).count() / 7);
}

std::string ListeningHistory::GetMonday(const std::string& date) {
    int y = 1970, m = 1, d = 1;
    ParseDate(date, y, m, d);
    struct tm t = {};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_isdst = -1;
    mktime(&t);
    // tm_wday: 0=Sun, 1=Mon, ..., 6=Sat
    // Days to go back to Monday
    int diff = (t.tm_wday == 0) ? 6 : (t.tm_wday - 1);
    int days = DateToDays(date) - diff;
    return DaysToDate(days);
}

std::string ListeningHistory::GetSunday(const std::string& date) {
    // Input is a Monday, output is the following Sunday
    int days = DateToDays(date) + 6;
    return DaysToDate(days);
}

std::string ListeningHistory::FormatDateShort(int year, int month, int day) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d/%02d", month, day);
    return buf;
}

// ---- StatsExportData ----

// Escape a UTF-8 string for embedding in JSON
static std::string JsonEscape(const std::wstring& s) {
    std::string u = WideToUtf8(s);
    std::string out;
    out.reserve(u.size());
    for (unsigned char c : u) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += (char)c;
                }
        }
    }
    return out;
}

// Quote a CSV field if it contains a separator, quote, or newline
static std::string CsvCell(const std::wstring& s) {
    std::string u = WideToUtf8(s);
    if (u.find_first_of(",\"\r\n") == std::string::npos) return u;
    std::string out = "\"";
    for (char c : u) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += "\"";
    return out;
}

// Format a number without trailing zeros (e.g. 1200.5 not 1200.500000)
static std::string FormatNum(double v) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%.2f", v);
    std::string s(buf);
    size_t dot = s.find('.');
    if (dot != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s.empty() ? "0" : s;
}

// Human readable duration, e.g. 34小时17分36秒
static std::string FormatDurationReadable(double seconds) {
    long long total = (long long)(seconds + 0.5);
    long long h = total / 3600;
    long long m = (total % 3600) / 60;
    long long s = total % 60;
    char buf[64];
    snprintf(buf, sizeof(buf), "%lld小时%lld分%lld秒", h, m, s);
    return buf;
}

std::string StatsExportData::ToJson(const ExportOptions& opt) const {
    std::string json = "{\n";

    if (opt.includeTotal)
        json += "  \"totalSeconds\": " + FormatNum(totalSeconds) + ",\n";

    if (opt.includeDaily) {
        json += "  \"dailyRecords\": [\n";
        for (size_t i = 0; i < dailyRecords.size(); i++) {
            const auto& r = dailyRecords[i];
            json += "    {\"date\":\"" + JsonEscape(r.date) + "\",";
            json += "\"weekday\":\"" + JsonEscape(r.weekday) + "\",";
            json += "\"seconds\":" + FormatNum(r.seconds) + "}";
            if (i < dailyRecords.size() - 1) json += ",";
            json += "\n";
        }
        json += "  ],\n";
    }

    if (opt.includeWeekly) {
        json += "  \"weeklyRecords\": [\n";
        for (size_t i = 0; i < weeklyRecords.size(); i++) {
            const auto& w = weeklyRecords[i];
            json += "    {\"label\":\"" + JsonEscape(w.label) + "\",";
            json += "\"dateRange\":\"" + JsonEscape(w.dateRange) + "\",";
            json += "\"seconds\":" + FormatNum(w.seconds) + "}";
            if (i < weeklyRecords.size() - 1) json += ",";
            json += "\n";
        }
        json += "  ],\n";
    }

    if (opt.includeTopSongs) {
        json += "  \"topSongs\": [\n";
        for (size_t i = 0; i < topSongs.size(); i++) {
            const auto& t = topSongs[i];
            json += "    {\"rank\":" + std::to_string(i + 1) + ",";
            json += "\"name\":\"" + JsonEscape(t.name) + "\",";
            json += "\"count\":" + std::to_string(t.count) + "}";
            if (i < topSongs.size() - 1) json += ",";
            json += "\n";
        }
        json += "  ],\n";
    }

    // Drop the trailing ",\n" left by the last included section, then close
    if (json.size() >= 2 && json.compare(json.size() - 2, 2, ",\n") == 0)
        json.erase(json.size() - 2);
    json += "\n}\n";
    return json;
}

std::string StatsExportData::ToCsv(const ExportOptions& opt) const {
    std::string csv;

    if (opt.includeDaily) {
        csv += "每日听歌记录\n";
        csv += "日期,星期,时长(秒)\n";
        for (const auto& r : dailyRecords) {
            csv += CsvCell(r.date) + "," + CsvCell(r.weekday) + "," + FormatNum(r.seconds) + "\n";
        }
        csv += "\n";
    }

    if (opt.includeWeekly) {
        csv += "每周统计\n";
        csv += "周次,日期范围,时长(秒)\n";
        for (const auto& w : weeklyRecords) {
            csv += CsvCell(w.label) + "," + CsvCell(w.dateRange) + "," + FormatNum(w.seconds) + "\n";
        }
        csv += "\n";
    }

    if (opt.includeTopSongs) {
        csv += "常听歌曲排行\n";
        csv += "排名,歌曲,次数\n";
        for (size_t i = 0; i < topSongs.size(); i++) {
            csv += std::to_string(i + 1) + "," + CsvCell(topSongs[i].name) + "," +
                   std::to_string(topSongs[i].count) + "\n";
        }
        csv += "\n";
    }

    if (opt.includeTotal) {
        csv += "总计\n";
        csv += "总时长(秒),总时长\n";
        csv += FormatNum(totalSeconds) + "," + FormatDurationReadable(totalSeconds) + "\n";
    }

    return csv;
}
