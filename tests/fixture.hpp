#pragma once

#include "../metrics.hpp"
#include <algorithm>
#include <utility>

namespace pulse {

// Synthetic dashboard input. All dates are relative to the supplied clock;
// this helper never opens a rollout, a desktop log or a preferences file.
inline View fixture(int64_t nowMs, int agents = 3) {
    constexpr int64_t hour = 3600, day = 24 * hour;
    const int64_t now = nowMs / 1000;
    const ModelChoice selected(L"gpt-6.3-astra", L"max");
    View view;
    view.Date = LocalDate(now);
    view.Desktop = true;
    view.Before = view.Picker = selected;
    view.Current = std::make_shared<Log>();
    Log& log = *view.Current;
    log.Id = L"fixture-main";
    log.Account = L"fixture-account";
    log.Directory = L"D:\\Projects\\Codex Pulse";
    log.Model = selected.Model;
    log.Effort = selected.Effort;
    log.Title = L"优化面板交互与内存占用";
    log.Running = true;
    log.At = nowMs;
    log.Started = nowMs - 160000;
    log.Window = 258400;
    log.Turns = log.Users = 9;
    log.Completed = 8;
    log.Commands = 21;
    log.Mcp = 4;
    log.Other = 3;
    log.Replies = 16;
    log.Thinking = 19;
    log.Compressions = 1;
    log.Ttft = {638, 903, 721, 544, 826, 754, 1036, 681};
    log.Route.Id = log.Route.Root = L"fixture-turn";
    log.Route.Started = log.Started;
    log.Route.Context = log.Route.Applied = selected;

    // Thirty-six requests over seven days, ending in a five-response turn.
    // Keep the context readout and the daily tiles tied to the same data.
    constexpr double speeds[] = {
        66.5, 71.3, 68.2, 74.6, 81.7, 77.4, 62.6, 55.4, 61.9, 69.2, 72.5, 79.8,
        76.1, 88.3, 92.4, 87.6, 77.5, 71.1, 80.6, 85.9, 73.5, 68.6, 64.2, 72.6,
        89.7, 98.8, 91.2, 77.3, 82.6, 77.1, 64.2, 73.1, 83.5, 84.4, 78.5, 86.3
    };
    log.Samples.reserve(36);
    for (int i = 0; i < 36; ++i) {
        Sample sample;
        const int offset = i < 18 ? 6 - i / 3 : 0;
        sample.At = nowMs - (offset ? offset * day + (2 - i % 3) * 40 : (35 - i) * 30) * 1000;
        sample.Id = L"fixture-response-" + std::to_wstring(i + 1);
        const int64_t output = 325 + (i * 137) % 710;
        const int64_t total = 9300 + i * 2200;
        sample.T.Input = total - output;
        sample.T.Cached = sample.T.Input * (71 + i * 7 % 22) / 100;
        sample.T.Output = output;
        sample.T.Reason = output * (38 + i % 13) / 100;
        sample.Wait = i % 8 == 6;
        sample.Seconds = static_cast<double>(output) / speeds[i];
        log.GenOutput += static_cast<double>(output);
        log.GenSeconds += sample.Seconds;
        log.Sum.Add(sample.T);
        const int date = LocalDate(sample.At / 1000);
        if (date / 100 == view.Date / 100) {
            view.Days[date].Add(sample.T);
            view.Month.Add(sample.T);
            if (date == view.Date) view.Today.Add(sample.T);
        }
        if (i < 31) {
            log.FinishedOutput += output;
            log.Elapsed += static_cast<int64_t>(sample.Seconds * 1000) + 7900;
        } else {
            log.Route.Response(log.Model, sample.At);
        }
        log.Samples.push_back(std::move(sample));
    }
    log.Last = log.Samples.back().T;
    log.Context = log.Last.Total();
    view.Choices.push_back({log.Title, log.Id, log.Model, log.At, log.Sum, log.Completed});
    view.Choices.push_back({L"检查图标定位", L"fixture-pins", L"gpt-6.2-sol",
                            nowMs - 7200000, {164500, 122470, 9845, 3215}, 4});
    view.Choices.push_back({L"整理本周用量趋势", L"fixture-usage", log.Model,
                            nowMs - day * 1000, {279304, 198671, 14173, 6958}, 6});
    view.Workspaces.push_back({log.Directory, true});
    for (const auto& sample : log.Samples) {
        auto& usage = view.Workspaces.front().Usage;
        const int date = LocalDate(sample.At / 1000);
        usage[UsageAll].Add(sample.T);
        if (date == view.Date) usage[UsageToday].Add(sample.T);
        if (date / 100 == view.Date / 100) usage[UsageMonth].Add(sample.T);
    }
    for (size_t i = 1; i < view.Choices.size(); ++i) {
        const auto& item = view.Choices[i];
        view.Workspaces.push_back({i == 1 ? L"D:\\Projects\\图标定位" : L"D:\\Examples\\用量分析"});
        auto& usage = view.Workspaces.back().Usage;
        const int date = LocalDate(item.At / 1000);
        usage[UsageAll].Add(item.Sum, item.Completed);
        if (date == view.Date) usage[UsageToday].Add(item.Sum, item.Completed);
        if (date / 100 == view.Date / 100) usage[UsageMonth].Add(item.Sum, item.Completed);
    }
    for (const auto& w : view.Workspaces) for (int i = 0; i < UsagePeriods; ++i)
        view.Account[i].Add(w.Usage[i].Sum, w.Usage[i].Requests);

    // Feed synthetic counters through the production trend and forecast
    // calculations. Include two full cycles before the active one so the
    // previous calendar week is populated even on a Sunday.
    const int64_t start = now - 78 * hour;
    constexpr int dailyUse[] = {11, 7, 9, 16, 8, 12, 5};
    for (int cycle = -2; cycle <= 0; ++cycle) {
        const int64_t begin = start + cycle * 7 * day;
        const int64_t reset = begin + 7 * day;
        int units = 0;
        for (int h = 0; h < 168 && begin + h * hour <= now; ++h) {
            if (h) units += dailyUse[((h - 1) / 24 - 2 * cycle) % 7];
            log.Weekly.push_back({begin + h * hour, reset, units / 24.0});
        }
    }
    view.Quota = Limits{nowMs, L"pro", {{300, now + 2 * hour + 1080, 82},
                                       {10080, start + 7 * day, 100 - log.Weekly.back().Used}}};
    log.Quota = view.Quota;
    view.Forecast = Week::Build(log.Weekly, view.Quota->Values.back(), now);
    view.QuotaTrend = Week::Trend(log.Weekly, now);

    agents = std::clamp(agents, 0, 128);
    view.Agents.reserve(agents);
    for (int i = 0; i < agents; ++i) {
        AgentRoute row;
        const std::wstring number = std::to_wstring(i + 1);
        row.Id = L"fixture-agent-" + number;
        row.Path = i == 0 ? L"/root/build" : i == 1 ? L"/root/review" :
                   i == 2 ? L"/root/test" : L"/root/worker-" + number;
        row.Depth = 1;
        row.Current = row.Running = true;
        row.State = L"运行中";
        row.At = nowMs - (i + 1) * 100;
        row.Dispatch = ModelChoice::FromRequest(log.Model, log.Effort);
        TurnRoute turn;
        turn.Id = L"fixture-agent-turn-" + number;
        turn.Root = log.Route.Id;
        turn.Started = nowMs - 52000;
        turn.Applied = turn.Context = selected;
        if (i != 2) turn.Response(log.Model, row.At);
        row.Check = RouteCheck(std::move(turn), row.Dispatch);
        view.Agents.push_back(std::move(row));
    }
    view.Files = static_cast<int>(view.Choices.size() + view.Agents.size());
    return view;
}

} // namespace pulse
