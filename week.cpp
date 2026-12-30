#include "metrics.hpp"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace pulse {
namespace {
constexpr int64_t day = 86400, week = 7 * day, step = week / 100;
constexpr int64_t epoch = 11644473600LL, maxSecond = 253402300799LL;
constexpr uint64_t ticks = 10000000;

bool ToSystemTime(int64_t seconds, SYSTEMTIME& result) {
    if (seconds < -epoch || seconds > maxSecond) return false;
    const uint64_t value = static_cast<uint64_t>(seconds + epoch) * ticks;
    const FILETIME file{static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
    return FileTimeToSystemTime(&file, &result) != FALSE;
}

bool FromSystemTime(const SYSTEMTIME& time, int64_t& result) {
    FILETIME file{};
    if (!SystemTimeToFileTime(&time, &file)) return false;
    const uint64_t value = (static_cast<uint64_t>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
    result = static_cast<int64_t>(value / ticks) - epoch;
    return true;
}

bool CalendarDate(int date, SYSTEMTIME& time) {
    if (date < 16010101 || date > 99991231) return false;
    time = {};
    time.wYear = static_cast<WORD>(date / 10000);
    time.wMonth = static_cast<WORD>(date / 100 % 100);
    time.wDay = static_cast<WORD>(date % 100);
    int64_t checked;
    return FromSystemTime(time, checked);
}

int DateKey(const SYSTEMTIME& time) {
    return time.wYear * 10000 + time.wMonth * 100 + time.wDay;
}

// Treat a calendar date as UTC only for date arithmetic. A local day may
// have 23 or 25 hours, whereas a quota cycle always spans 604800 seconds.
int ShiftCalendar(int date, int days, bool previousMonday = false) {
    SYSTEMTIME time{};
    int64_t seconds;
    if (!CalendarDate(date, time) || !FromSystemTime(time, seconds)) return 0;
    // The FILETIME epoch fell on a Monday.
    if (previousMonday) days = -7 - static_cast<int>((seconds + epoch) / day % 7);
    return ToSystemTime(seconds + day * days, time) ? DateKey(time) : 0;
}

using Points = std::vector<const Reading*>;
using Iterator = Points::iterator;

// Multiple conversations may report a shared counter within the same second.
// Keep one observation at its highest value, including at a late baseline.
Iterator Chronological(Iterator first, Iterator end) {
    std::sort(first, end, [](const Reading* a, const Reading* b) {
        return a->At == b->At ? a->Used > b->Used : a->At < b->At;
    });
    return std::unique(first, end, [](const Reading* a, const Reading* b) {
        return a->At == b->At;
    });
}

// A counter is shared by multiple conversations. Keep its high-water mark
// within one reset cycle so repeated or lagging samples add no extra usage.
std::map<int, double> DailyInCycle(Iterator first, Iterator end, int64_t start) {
    end = Chronological(first, end);
    std::map<int, double> daily;
    const auto& baseline = **first;
    const bool late = baseline.At > start + 3600;
    double level = late ? baseline.Used : 0;
    int date = 0;
    int64_t nextMidnight = 0;
    for (auto it = first; it != end; ++it) {
        const auto& p = **it;
        if (!date || p.At >= nextMidnight) {
            date = LocalDate(p.At);
            nextMidnight = LocalMidnight(ShiftDate(date, 1));
        }
        // An isolated late, nonzero baseline gives no daily measurement.
        // A second observation on the same date can still establish zero.
        if (date && !(it == first && late && p.Used > 0))
            daily[date] += std::max(0.0, p.Used - level);
        level = std::max(level, p.Used);
    }
    return daily;
}
} // namespace

int LocalDate(int64_t unixSeconds) {
    SYSTEMTIME utc{}, local{};
    if (!ToSystemTime(unixSeconds, utc) ||
        !SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local)) return 0;
    return DateKey(local);
}

int64_t LocalMidnight(int date) {
    SYSTEMTIME local{}, utc{};
    int64_t seconds;
    if (!CalendarDate(date, local) ||
        !TzSpecificLocalTimeToSystemTimeEx(nullptr, &local, &utc) ||
        !FromSystemTime(utc, seconds)) return -1;
    return seconds;
}

int ShiftDate(int date, int days) {
    return ShiftCalendar(date, days);
}

int Week::RemainingPercent(int64_t seconds) {
    return static_cast<int>((std::clamp<int64_t>(seconds, 0, week) + step / 2) / step);
}

int Week::FirstDay(int date, bool previousWeek) {
    return ShiftCalendar(date, -6, previousWeek);
}

QuotaPeriod::QuotaPeriod(const TrendDays& days, int today, bool previous) {
    const int start = Week::FirstDay(today, previous);
    Values.fill(-1);
    double sum = 0;
    for (int i = 0; i < 7; ++i) {
        Dates[i] = ShiftDate(start, i);
        auto it = days.find(Dates[i]);
        if (it == days.end() || it->second.empty()) continue;
        const auto& parts = it->second;
        Split |= parts.size() > 1;
        Values[i] = std::accumulate(parts.begin(), parts.end(), 0.);
        sum += Values[i];
        ++Count;
    }
    if (Count) Mean = sum / Count;
}

TrendDays Week::Trend(const std::vector<Reading>& history, int64_t now) {
    Points points;
    for (const auto& p : history) {
        if (p.At <= now && p.At < p.Reset && p.Reset >= -epoch && p.Reset <= maxSecond &&
            p.At >= p.Reset - week - 60 && std::isfinite(p.Used)) points.push_back(&p);
    }
    std::sort(points.begin(), points.end(), [](const Reading* a, const Reading* b) {
        return a->Reset < b->Reset;
    });
    TrendDays result;
    for (auto first = points.begin(); first != points.end();) {
        const int64_t reset = (*first)->Reset;
        auto end = first + 1;
        // Readings up to a minute either side of the reported reset can
        // span two minutes. Bound the whole group to prevent drift chains.
        while (end != points.end() && (*end)->Reset <= reset + 120) ++end;
        // Keep separate portions when two cycles share one local date.
        for (const auto& entry : DailyInCycle(first, end, reset - week))
            result[entry.first].push_back(entry.second);
        first = end;
    }
    return result;
}

std::optional<Week> Week::Build(const std::vector<Reading>& history, const WindowLimit& quota,
                                int64_t now) {
    if (quota.Minutes != 10080 || now < -epoch || now > maxSecond ||
        quota.Reset <= now || quota.Reset > now + week + 60 || !std::isfinite(quota.Remaining))
        return std::nullopt;
    const int64_t start = quota.Reset - week;
    Points points;
    for (const auto& p : history) {
        if (p.Reset >= quota.Reset - 60 && p.Reset <= quota.Reset + 60 &&
            p.At >= start - 60 && p.At <= now && p.At < p.Reset && std::isfinite(p.Used)) points.push_back(&p);
    }
    if (points.empty()) return std::nullopt;

    Week w;
    w.Reset = quota.Reset;
    w.Marker = RemainingPercent(quota.Reset - now);
    points.erase(Chronological(points.begin(), points.end()), points.end());
    const auto& last = *points.back();
    w.Used = 100 - quota.Remaining;
    w.Stale = now - last.At > 10800;
    if (w.Used >= 100) {
        w.Exhaust = last.At;
        return w;
    }
    if (w.Stale) return w;
    const auto& first = **std::lower_bound(points.begin(), points.end(), last.At - day,
        [](const Reading* p, int64_t cutoff) { return p->At < cutoff; });
    w.Span = last.At - first.At;
    if (w.Span < 7200) return w;
    w.Rate = std::max(0.0, w.Used - first.Used) * day / static_cast<double>(w.Span);
    if (w.Rate > 0) {
        const double untilEmpty = quota.Remaining * day / w.Rate;
        if (untilEmpty < static_cast<double>(quota.Reset - now))
            w.Exhaust = now + static_cast<int64_t>(std::ceil(untilEmpty));
    }
    return w;
}
} // namespace pulse
