#include "../metrics.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace pulse;
constexpr int64_t day = 86400;

void Check(bool ok, const char* description) {
    if (!ok) throw std::runtime_error(description);
}

void Dates() {
    Check(Week::FirstDay(20260101, false) == 20251226, "rolling seven days");
    Check(Week::FirstDay(20260101, true) == 20251222, "previous week at year boundary");
    for (int i = 0; i < 7; ++i)
        Check(Week::FirstDay(20260105 + i, true) == 20251229, "previous Monday");
    Check(ShiftDate(20240301, -1) == 20240229 && ShiftDate(21000228, 1) == 21000301,
          "calendar leap days");
    Check(ShiftDate(20260229, 1) == 0 && LocalMidnight(0) == -1, "invalid dates");
    const auto midnight = LocalMidnight(20260101);
    Check(LocalDate(midnight) == 20260101 && LocalDate(midnight - 1) == 20251231,
          "local midnight boundary");
}

void Forecast() {
    const int64_t now = LocalMidnight(20261214) + 15 * 3600;
    WindowLimit quota{10080, now + 5 * day, 70};
    auto point = [&](int64_t ago, double used) { return Reading{now - ago, quota.Reset, used}; };
    auto first = point(day, 10), mid = point(16 * 3600, 20), last = point(0, 30);
    mid.Reset += 2;
    auto old = point(1200, 98);
    old.Reset -= day * 7;
    const std::vector<Reading> history{old, last, first, mid, mid, last};
    auto w = Week::Build(history, quota, now);
    Check(w && QuotaPeriod(Week::Trend(history, now), LocalDate(now)).Values.back() == 10 &&
          w->Rate == 20 && w->Marker == 71 &&
          w->Exhaust == now + 302400 && w->Span == day, "pace, ETA, jitter and duplicates");
    for (int i = 0; i < 100; ++i) {
        auto t = quota.Reset - 7 * day + i * 6048;
        auto mark = Week::Build({point(now - t, 30)}, quota, t);
        Check(mark && mark->Marker == 100 - i, "weekly steps");
        Check(Week::RemainingPercent(i * 6048 + 3023) == i &&
              Week::RemainingPercent(i * 6048 + 3024) == i + 1, "half up rounding");
    }
    Check(Week::RemainingPercent(-1) == 0 && Week::RemainingPercent(1) == 0 &&
          Week::RemainingPercent(604805) == 100, "clamped week edges");
    Check(!Week::Build(history, quota, quota.Reset) && !Week::Build({}, quota, now) &&
          !Week::Build(history, WindowLimit{300, now + 1, 40}, now), "invalid cycle");
    Check(Week::Build({last}, quota, now).value().Rate < 0, "short sample");
    Check(Week::Build(history, quota, now + 10800).value().Rate == 20 &&
          Week::Build(history, quota, now + 10801).value().Stale, "stale after three hours");
    Check(Week::Build({point(7199, 20), last}, quota, now).value().Rate < 0 &&
          Week::Build({point(7200, 20), last}, quota, now).value().Rate == 120, "two hour span");
    auto slow = Week::Build({point(day, 28), last}, quota, now);
    auto flat = Week::Build({point(day, 30), last}, quota, now);
    Check(slow && slow->Rate == 2 && slow->Exhaust == 0, "survives reset");
    Check(flat && flat->Rate == 0 && flat->Exhaust == 0, "no usage");
    quota.Remaining = 0;
    Check(Week::Build({point(0, 100)}, quota, now).value().Exhaust == now, "exhausted");
}

void Trend() {
    const auto t = LocalMidnight(20260101), reset = t + 21600, next = reset + 7 * day;
    std::vector<Reading> points{
        {t - 2 * day, reset, 23}, {t - 3600, reset, 29}, {t + 3600, reset, 30},
        {t + 3602, reset + 3, 30}, {t + 7200, reset, 28}, {reset + 2, next, 0},
        {reset + 120, next, 7}, {reset + 120, next, 7}, {t + day + 5400, next, 7},
        {t + 3 * day + 3600, next, 11}, {t + 4 * day, next, 80}, {reset + 10, reset, 92}
    };
    std::reverse(points.begin(), points.end());
    const auto days = Week::Trend(points, t + 3 * day + 7200);
    Check(days.size() == 4 && !days.count(20251230), "unknown baseline and expired points");
    Check(days.at(20251231) == std::vector<double>{6} &&
          days.at(20260101) == std::vector<double>{1, 7}, "reset portions and stale counters");
    Check(days.at(20260102) == std::vector<double>{0} && !days.count(20260103) &&
          days.at(20260104) == std::vector<double>{4}, "zero, gap and resumed usage");
    Check(Week::Trend({}, t).empty(), "empty history");
    Check(Week::Trend({{reset + 3600, next, 8}}, next).at(20260101).front() == 8,
          "known baseline at first hour");
    Check(Week::Trend({{reset + 3601, next, 8}}, next).empty(), "late standalone baseline");
    Check(Week::Trend({{reset + 3601, next, 8}, {reset + 4000, next + 60, 7}}, next)
          .at(20260101) == std::vector<double>{0}, "second reading establishes zero");
    Check(Week::Trend({{reset + 3601, next, 8}, {reset + 3601, next, 9}}, next).empty(),
          "duplicates in same second do not validate a late baseline");
    Check(Week::Trend({{reset + 65, next - 60, 4}, {reset + 66, next + 60, 4}}, next)
          .at(20260101) == std::vector<double>{4}, "two-sided reset jitter");
    const QuotaPeriod gaps(days, 20260104);
    Check(gaps.Count == 4 && gaps.Mean == 4.5 && gaps.Values[5] < 0 && gaps.Values[4] == 0,
          "unknown days excluded and measured zeros included");
    const TrendDays split{{20261220,{81}}, {20261221,{40}}, {20261222,{8}},
                         {20261223,{22}}, {20261224,{10,20}}, {20261225,{0,15}}, {20261226,{14,65}}};
    const QuotaPeriod recent(split, 20261226), previous(split, 20261226, true), empty({},20261226);
    Check(recent.Count == 7 && recent.Split && recent.Values.back() == 79 && recent.Mean == 275. / 7,
          "reset-day total and seven observed days, independent of forecast velocity");
    Check(previous.Count == 1 && previous.Mean == 81 && previous.Dates[6] == 20261220 &&
          empty.Mean < 0 && empty.Count == 0, "previous calendar week and absent observations");
    Check(QuotaPeriod({{20261226,{75,60}}}, 20261226).Mean == 135,
          "a real reset-day sum can exceed 100 percent");
}
} // namespace

int main() {
    try {
        Dates();
        Forecast();
        Trend();
        std::cout << "PASS | local dates, weekly pace, 100 markers, ETA, duplicate counters, "
                     "stale cutoff, baseline, split reset day and gaps\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL | " << error.what() << '\n';
        return 1;
    }
    return 0;
}
