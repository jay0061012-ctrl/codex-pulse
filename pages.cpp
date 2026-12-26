#include "ui.hpp"
#include <array>
#include <initializer_list>
#include <utility>

namespace pulse::ui {
namespace {
constexpr double width = 328, left = 16, inner = width - 2 * left, right = left + inner;
constexpr double rowHeight = 25.25;
constexpr Color uncached = 0x999DA8, output = 0xD3D6DF;
using std::to_wstring;

S burn(double value) { return value < 0 ? L"-" : pct(value); }
S month(int key) { return to_wstring(key / 100 % 100); }
S day(int key) { return to_wstring(key % 100); }
S dayLabel(int key) { return month(key) + L" 月 " + day(key) + L" 日"; }
S padded(int value) { return (value < 10 ? L"0" : L"") + to_wstring(value); }
S limitName(int64_t minutes) {
    if (minutes == 10080) return L"每周额度";
    return minutes % 60 == 0 ? to_wstring(minutes / 60) + L" 小时额度" : to_wstring(minutes) + L" 分钟额度";
}
double dailyScale(const QuotaPeriod& period) {
    const auto peak = *std::max_element(period.Values.begin(), period.Values.end());
    return std::max(100., std::ceil(peak / 20) * 20);
}
S portions(const std::vector<double>& parts) {
    S label;
    for (double value : parts) label += (label.empty() ? L"" : L" + ") + burn(value);
    return label;
}

// A single top-to-bottom cursor keeps layout, clipping and hit regions in
// the same logical coordinates, even while a card changes height.
struct Pages {
    Canvas& c;
    const View& v;
    const State& state;
    int64_t now;
    double y = 0;
    size_t tile = 0;

    void begin() {
        tile = c.tile(0, y, width);
        y += 12;
    }
    void end() {
        y += 12;
        c.end(tile, y);
        y += 8;
    }
    void tip(double x, double top, double w, double h, const S& label) {
        if (!label.empty()) c.hit(x, top, w, h, Noop, 0, label, L"", None);
    }
    void note(const S& label, double size = 12, Color color = Dim) {
        y += c.note(left, y, inner, label, size, color);
    }
    void div(double gap = 10) {
        c.line(left, y + gap + .5, right, y + gap + .5);
        y += gap * 2 + 1;
    }
    void more(double x, double top, double w, double h, const S& label, int page, const S& hint) {
        c.hit(x, top, w, h, Go, page, hint);
        c.text(x + 3, top, w - 21, h, label, 12, Blue, true);
        c.icon(x + w - 16, top + (h - 13) / 2, 13, L"right", Blue);
    }
    void heading(const S& icon, const S& title, const S& extra, Color color = Sub,
                 double size = 12, bool bold = false, int page = 0, const S& hint = L"") {
        const double h = page ? 21 : 19;
        double w = std::min(175., measure(extra, size, page || bold) + (page ? 23 : 2));
        c.icon(left, y + (h - 16) / 2, 16, icon);
        c.text(left + 24, y, inner - 30 - w, h, title, 14, Text, true);
        if (page) more(right - w, y, w, h, extra, page, hint);
        else c.text(right - w, y, w, h, extra, size, color, bold, Right);
        y += h;
    }
    void item(const S& label, const S& value, Color color = Text) {
        double w = std::min(178., measure(value, 13, true) + 3);
        c.text(left, y, inner - w - 6, rowHeight, label, 12.5, Sub);
        c.text(right - w, y, w, rowHeight, value, 13, color, true, Right);
        y += rowHeight;
    }
    void number(double x, double top, double w, double h, const S& value, const S& unit,
                double size, double unitSize, double gap, double rise, Color color = Sub) {
        const double valueW = unit.empty() ? w :
            std::max(0., std::min(measure(value, size, true) + 1, w - gap - measure(unit, unitSize) - 2));
        c.text(x, top, valueW, h, value, size, Text, true);
        if (!unit.empty()) c.text(x + valueW + gap, top + rise, w - valueW - gap, h - rise, unit, unitSize, color);
    }
    void stat(int column, int count, const S& label, const S& value, const S& unit = L"",
              Color dot = None, const S& hint = L"", double size = 15) {
        const double w = inner / count, x = left + column * w, pad = dot == None ? 0 : 11;
        if (dot != None) c.ellipse(x, y + 5, 6, 6, dot);
        c.text(x + pad, y, w - pad, 16, label, 12, Sub);
        number(x, y + 18, w - 3, 19, value, unit, size, 12, 4, 2, Dim);
        tip(x, y, w, 37, hint);
    }
    void mix(std::initializer_list<std::pair<int64_t,Color>> parts, double h = 7) {
        double total = 0;
        for (const auto& part : parts) if (part.first > 0) total += static_cast<double>(part.first);
        if (!total) c.rect(left, y, inner, h, Track, h / 2);
        double x = left, sum = 0;
        for (const auto& part : parts) {
            if (part.first <= 0) continue;
            sum += static_cast<double>(part.first);
            const double stop = left + inner * sum / total, w = stop - x;
            // Clip a common rounded track. Even a segment narrower than a
            // pixel must not turn the entire outer cap into a square.
            if (w > 0) {
                c.rect(left, y, inner, h, part.second, h / 2);
                c.ops.back().clip = {x, y, w, h};
            }
            x = stop;
        }
        y += h;
    }
    void link() { y += routeLink(c, v, 0, y, width, false) + 8; }

    void speedCard(const Log& log) {
        const auto* last = log.Samples.empty() ? nullptr : &log.Samples.back();
        const auto& ttft = log.Ttft;
        double peak = 0, median = 0;
        for (const auto& sample : log.Samples) peak = std::max(peak, sample.Speed());
        if (!ttft.empty()) {
            auto sorted = ttft;
            auto middle = sorted.begin() + sorted.size() / 2;
            std::nth_element(sorted.begin(), middle, sorted.end());
            median = static_cast<double>(*middle);
            if (sorted.size() % 2 == 0)
                median = (median + static_cast<double>(*std::max_element(sorted.begin(), middle))) / 2;
        }
        const S hint = !last || last->Seconds <= 0 ? L"等待数据" : last->Wait ? L"估算 · 含等待" : L"估算";
        begin();
        heading(L"pulse", L"生成速度", hint, Blue, 12, false, state.page == 5 ? 0 : 5, L"查看测速口径与最近请求");
        y += 4;
        number(left, y, inner - 128, 41, rate(last ? last->Speed() : 0), L"tok/s", 31, 14, 6, 10);
        spark(c, right - 124, y + .5, 124, 40, log);
        y += 41;
        div(8);
        stat(0, 2, L"会话均速", rate(log.GenSeconds > 0 ? log.GenOutput / log.GenSeconds : 0), L"tok/s");
        stat(1, 2, L"端到端", rate(log.Elapsed > 0 ? log.FinishedOutput * 1000. / log.Elapsed : 0), L"tok/s");
        y += 45;
        const S latency = timeMs(median) + L" / " + timeMs(ttft.empty() ? 0. : static_cast<double>(ttft.back()));
        stat(0, 2, L"首字 P50 / 最近", latency, L"", None, latency, 13.5);
        stat(1, 2, L"峰值速度", rate(peak), L"tok/s", None, L"", 13.5);
        y += 37;
        end();
    }
    void usageCard(const Log& log) {
        const auto& t = log.Sum;
        begin();
        heading(L"token", L"本对话用量", L"用量明细", Blue, 12, false, 2, L"查看本月每日用量");
        y += 5;
        number(left, y, inner - 104, 36, format(static_cast<double>(t.Total())), L"tokens", 27, 13, 6, 7);
        tip(left, y, inner - 104, 36, num(t.Total()) + L" tokens · 本会话累计");
        c.text(right - 104, y, 104, 36, L"缓存命中 " + pct(t.Hit()), 12, Sub, false, Right);
        y += 44;
        mix({{t.Cached,Ink}, {t.Uncached(),uncached}, {t.Output,output}});
        y += 12;
        stat(0, 3, L"缓存读取", format(static_cast<double>(t.Cached)), L"", Ink, num(t.Cached));
        stat(1, 3, L"未缓存输入", format(static_cast<double>(t.Uncached())), L"", uncached, num(t.Uncached()));
        stat(2, 3, L"输出", format(static_cast<double>(t.Output)), L"", output, num(t.Output));
        y += 37;
        div(8);
        stat(0, 2, L"今日", format(static_cast<double>(v.Today.Total())), L"tokens", None, num(v.Today.Total()));
        stat(1, 2, L"本月", format(static_cast<double>(v.Month.Total())), L"tokens", None, num(v.Month.Total()));
        y += 37;
        end();
    }
    void limitRow(int64_t minutes) {
        const WindowLimit* limit = nullptr;
        if (v.Quota) for (const auto& item : v.Quota->Values) {
            if (item.Minutes == minutes) { limit = &item; break; }
        }
        const bool valid = limit && fresh(*limit, now);
        const double h = valid ? 20 : 16, top = y;
        c.icon(left, y + (h - 15) / 2, 15, minutes == 300 ? L"clock" : L"cal");
        const S label = limitName(minutes);
        const double labelWidth = std::min(110., measure(label, 12.5) + 2);
        c.text(left + 21, y, labelWidth, h, label, 12.5, Sub);
        if (!valid) {
            c.text(right - 95, y, 95, h, limit ? L"等待更新" : L"-", 12, Dim, false, Right);
            y += h;
            return;
        }
        const S remaining = pct(limit->Remaining);
        double amountWidth = measure(remaining, 15, true) + 2;
        if (limit->Reset > 0)
            c.text(left + 25 + labelWidth, y, inner - 33 - labelWidth - amountWidth, h,
                   leftTime(limit->Reset - now / 1000) + L" 后重置", 12, Blue, false, Right);
        c.text(right - amountWidth, y, amountWidth, h, remaining, 15, Text, true, Right);
        y += h + 6;
        if (minutes == 10080) {
            const auto* week = v.Forecast ? &*v.Forecast : nullptr;
            weekBar(c, left, y, inner, 7, limit->Remaining, week);
            y += 18;
            if (week) {
                y += 4;
                c.text(left, y, 125, 16, L"本周期已用 " + burn(week->Used), 12, Sub);
                c.text(left + 125, y, inner - 125, 16, L"本周时间剩余 " + pct(week->Marker), 12, Sub, false, Right);
                y += 23;
                const QuotaPeriod recent(v.QuotaTrend, v.Date ? v.Date : LocalDate(now / 1000));
                c.text(left, y, 113, 16, L"今日消耗 " + pct(recent.Values.back()), 12, Sub);
                c.text(left + 113, y, inner - 113, 16, L"预计耗尽  " + outcome(*week), 12, week->Exhaust > 0 ? Amber : Text, false, Right);
                y += 16;
            }
        } else {
            c.bar(left, y, inner, 6, limit->Remaining, limit->Remaining < 15 ? Amber : Ink);
            y += 6;
        }
        tip(left, top, inner, y - top, limit->Reset > 0 ? local(limit->Reset * 1000, L"yyyy-MM-dd HH:mm:ss") + L" 重置" : L"无重置时间");
    }
    void quotaCard() {
        const S plan = v.Quota ? v.Quota->Plan : L"";
        begin();
        heading(L"quota", L"账号共享额度", state.page != 6 && plan.empty() ? L"详情" : planName(plan),
                Blue, 12, false, state.page == 6 ? 0 : 6, L"查看额度记录与重置时间");
        y += 12;
        limitRow(300);
        y += 12;
        limitRow(10080);
        if (v.Quota) for (const auto& item : v.Quota->Values) {
            if (item.Minutes == 300 || item.Minutes == 10080) continue;
            y += 10;
            limitRow(item.Minutes);
        }
        end();
    }
    void contextCard(const Log& log) {
        const double used = log.Window > 0 && log.Context > 0 ? 100. * log.Context / log.Window : -1;
        begin();
        heading(L"pie", L"上下文窗口", model(log.Model));
        y += 6;
        number(left, y, 130, 33, pct(used), L"已用", 25, 12, 6, 6);
        S amount = log.Context > 0 ? format(static_cast<double>(log.Context)) : L"—";
        amount += L" / " + (log.Window > 0 ? format(static_cast<double>(log.Window)) : L"—") + L" tokens";
        c.text(left + 130, y, inner - 130, 33, amount, 12, Sub, false, Right);
        tip(left + 130, y, inner - 130, 33, num(log.Context) + L" / " + num(log.Window));
        y += 40;
        c.bar(left, y, inner, 6, used, used >= 85 ? Amber : Blue);
        y += 14;
        const bool detail = state.page == 3;
        const double h = detail ? 16 : 21;
        S steps = to_wstring(log.Turns) + L" 轮  ·  " + to_wstring(log.Steps()) + L" 步  ·  已压缩 " + num(log.Compressions) + L" 次";
        c.text(left, y, inner - (detail ? 40 : 78), h, steps, 12.5, Sub);
        if (detail) c.text(right - 36, y, 36, h, L"估算", 12, Dim, false, Right);
        else more(right - 73, y, 73, h, L"步骤明细", 3, L"查看上下文与工具分布");
        y += h;
        end();
    }

    void sessions() {
        c.rect(0, y, width, 42, 0x253143, 8);
        c.hit(0, y, width, 42, SelectSession, 0, L"跟随当前窗口的对话");
        c.text(12, y, width - 50, 42, L"跟随当前对话", 13, Blue, true);
        c.icon(width - 30, y + 12, 18, v.Manual ? L"target" : L"check", Blue);
        y += 53;
        y += c.note(5, y, width - 10, v.Desktop ? L"本窗口的对话池 · " + to_wstring(v.Choices.size()) +
            L" 条\n锁定只在当前对话生效。切到其他对话时，面板会跟随切换。" : L"当前显示本机最近的对话。");
        y += 12;
        for (const auto& choice : v.Choices) {
            const bool selected = v.Current && v.Current->Id == choice.Id;
            const S title = choice.Label();
            c.rect(0, y, width, 62, Card, 8);
            c.hit(0, y, width, 62, SelectSession, 0, title, choice.Id);
            c.text(12, y + 12, width - 46, 17, title, 13, Text, true);
            c.icon(width - 28, y + 12, 16, selected ? L"check" : L"pin", selected ? Blue : Dim);
            c.text(12, y + 34, width - 24, 16, local(choice.At, L"MM/dd HH:mm") + L"   ·   " +
                   model(choice.Model) + L"   ·   " + format(static_cast<double>(choice.Sum.Total())) + L" tokens", 12, Dim);
            y += 68;
        }
    }
    void tabs(double x, double w, Action action, int selected, std::initializer_list<const wchar_t*> labels) {
        const double cell = (w - 4) / labels.size();
        c.rect(x, y, w, 30, action == UsageTab ? Card : Base, 9);
        int i = 0;
        for (const auto* label : labels) {
            const double start = x + 2 + cell * i;
            const bool active = selected == i;
            if (active) c.rect(start, y + 2, cell, 26, 0x273C5B, 8);
            c.hit(start, y + 2, cell, 26, action, i, L"", L"", active ? None : 0x282F3C);
            c.text(start, y + 2, cell, 26, label, action == UsageTab ? 13 : 12,
                   active ? Blue : Sub, active, Center);
            ++i;
        }
    }
    static S folderName(const S& path) {
        if (path.empty()) return L"未识别目录";
        const auto pos = path.find_last_of(L"\\/");
        return pos == S::npos || pos + 1 == path.size() ? path : path.substr(pos + 1);
    }
    void workspaces() {
        const auto period = state.period;
        const auto& all = v.Account[period];
        const int64_t total = all.Sum.Total();
        const auto ranking = v.RankedWorkspaces(period);
        const auto share = [total](int64_t amount) { return total ? amount * 100. / total : 0.; };
        const auto active = std::find_if(v.Workspaces.begin(), v.Workspaces.end(),
                                         [](const Workspace& w) { return w.Current; });
        begin();
        c.icon(left, y + 7, 16, L"target", Blue);
        c.text(left + 22, y, 114, 30, v.Manual ? L"锁定会话工作区" : L"当前工作区", 14, Text, true);
        tabs(right - 154, 154, SwitchPeriod, period, {L"今日", L"本月", L"全部"});
        y += 36;
        if (active == v.Workspaces.end()) {
            note(L"这条会话没有记录工作目录，无法确定当前工作区。", 12.5, Sub);
        } else {
            const auto& group = active->Usage[period];
            const auto& t = group.Sum;
            c.text(left, y, inner - 103, 20, folderName(active->Path), 13, Sub, true);
            c.text(right - 103, y, 103, 20, L"占全部 " + pct(share(t.Total())), 12, Blue, true, Right);
            tip(left, y, inner, 20, active->Path);
            y += 21;
            number(left, y, inner, 31, num(t.Total()), L"tokens", 21, 12, 6, 5);
            y += 39;
            mix({{t.Cached, Ink}, {t.Uncached(), uncached}, {t.Output, output}});
            y += 12;
            stat(0, 3, L"缓存读取", format(static_cast<double>(t.Cached)), L"", Ink, num(t.Cached));
            stat(1, 3, L"未缓存输入", format(static_cast<double>(t.Uncached())), L"", uncached, num(t.Uncached()));
            stat(2, 3, L"输出", format(static_cast<double>(t.Output)), L"", output,
                 num(t.Output) + L"  ·  其中推理 " + num(t.Reason));
            y += 45;
            c.text(left, y, inner / 2, 19, num(group.Requests) + L" 次请求", 12, Sub);
            c.text(left + inner / 2, y, inner / 2, 19, L"缓存命中率 " + pct(t.Hit()), 12, Sub, false, Right);
            y += 19;
        }
        end();

        begin();
        heading(L"token", L"工作区排行", v.Current->KnownAccount() ?
                L"本机同账号  ·  " + to_wstring(ranking.size()) + L" 项" : L"仅本会话", Dim);
        y += 8;
        item(L"全部合计", num(total) + L" tokens", Blue);
        tip(left, y - rowHeight, inner, rowHeight, num(all.Requests) + L" 次请求\n缓存读取 " + num(all.Sum.Cached)
            + L"\n未缓存输入 " + num(all.Sum.Uncached()) + L"\n输出 " + num(all.Sum.Output));
        constexpr int perPage = 8;
        const int count = static_cast<int>(ranking.size()), pages = (count + perPage - 1) / perPage;
        const int page = std::clamp(state.workspacePage, 0, std::max(0, pages - 1));
        if (pages > 1) {
            y += 4;
            c.text(left, y, 140, 24, L"第 " + to_wstring(page + 1) + L" / " + to_wstring(pages) + L" 页", 12, Dim);
            for (int delta : {-1, 1}) {
                const double x = right - (delta < 0 ? 122 : 58);
                const int to = page + delta;
                const bool enabled = to >= 0 && to < pages;
                if (enabled) c.hit(x, y, 58, 24, WorkspacePage, to);
                c.text(x, y, 58, 24, delta < 0 ? L"上一页" : L"下一页", 12, enabled ? Blue : Dim, true, Center);
            }
            y += 24;
        }
        div(7);
        if (!count) note(L"所选时段没有用量记录。");
        for (int i = page * perPage; i < std::min(count, (page + 1) * perPage); ++i) {
            const auto& row = *ranking[i];
            const auto& usage = row.Usage[period];
            const int64_t amount = usage.Sum.Total();
            const Color color = row.Current ? Blue : Text;
            const S label = folderName(row.Path);
            c.text(left, y, 25, 21, to_wstring(i + 1), 12, row.Current ? Blue : Dim, true);
            c.text(left + 25, y, inner - 153, 21, label, 13, color, true);
            c.text(right - 126, y, 70, 21, format(static_cast<double>(amount)), 12.5, color, true, Right);
            c.text(right - 55, y, 55, 21, pct(share(amount)), 12, row.Current ? Blue : Sub, false, Right);
            c.bar(left + 25, y + 26, inner - 25, 4, share(amount), row.Current ? Ink : 0x7489AB);
            tip(left, y, inner, 35, (row.Path.empty() ? label : row.Path) + L"\n" +
                num(amount) + L" tokens  ·  " + num(usage.Requests) + L" 次请求");
            y += 41;
        }
        if (v.Current->KnownAccount())
            note(L"按会话启动目录汇总，含归档和命令行。子代理优先计入父会话。悬停查看路径和请求数。");
        else note(L"缺少账号标识，仅统计本会话。");
        end();
    }
    void usage(const Log& log) {
        tabs(0, width, UsageTab, state.workspaces ? 1 : 0, {L"本会话", L"工作区统计"});
        y += 38;
        if (state.workspaces) { workspaces(); return; }
        const auto& t = log.Sum;
        begin();
        heading(L"token", L"本会话", format(static_cast<double>(t.Total())) + L" tokens", Blue, 14, true);
        div();
        item(L"缓存读取", num(t.Cached));
        item(L"未缓存输入", num(t.Uncached()));
        item(L"输出（含推理）", num(t.Output));
        item(L"其中推理输出", num(t.Reason));
        div();
        item(L"全部请求", num(static_cast<int64_t>(log.Samples.size())));
        item(L"合计", num(t.Total()));
        item(L"缓存命中率", pct(t.Hit()));
        end();
        begin();
        const int date = v.Date ? v.Date : LocalDate(now / 1000);
        heading(L"cal", to_wstring(date / 10000) + L" 年 " + month(date) + L" 月",
                format(static_cast<double>(v.Month.Total())) + L" tokens", Blue, 14, true);
        div();
        int64_t peak = 0;
        for (auto& entry : v.Days) peak = std::max(peak, entry.second.Total());
        for (auto it = v.Days.rbegin(); it != v.Days.rend(); ++it) {
            const int d = it->first;
            const int64_t total = it->second.Total();
            item(d == date ? L"今天" : padded(d / 100 % 100) + L"/" + padded(d % 100), num(total));
            c.bar(left, y + 2, inner, 5, peak ? 100. * total / peak : 0);
            y += 15;
        }
        y += 8;
        note(L"只统计这条对话，按本地日期汇总。账号总量可在额度详情查看。");
        end();
    }
    void contextDetails(const Log& log) {
        contextCard(log);
        link();
        begin();
        heading(L"chart", L"会话步骤", to_wstring(log.Steps()) + L" 步", Sub, 13);
        y += 15;
        mix({{log.Tools(),0xB8BDCA}, {log.Replies,0x4789FF}, {log.Users,Green}, {log.Thinking,0x767982}}, 10);
        y += 8;
        item(L"工具与命令", num(log.Tools()), 0xC4CAD6);
        item(L"模型回复", num(log.Replies), Blue);
        item(L"用户输入", num(log.Users), Green);
        item(L"推理步骤", num(log.Thinking), 0xBABDC4);
        div();
        item(L"命令 / 文件修改", num(log.Commands));
        item(L"MCP 调用", num(log.Mcp));
        item(L"其他工具", num(log.Other));
        end();
        const auto& t = log.Last;
        begin();
        heading(L"pie", L"最近请求构成", format(static_cast<double>(t.Total())) + L" tokens", Blue, 13);
        y += 14;
        mix({{t.Cached,Blue}, {t.Uncached(),Green}, {t.Output,Sub}});
        y += 8;
        item(L"缓存读取", num(t.Cached), Blue);
        item(L"未缓存输入", num(t.Uncached()), Green);
        item(L"输出", num(t.Output));
        item(L"缓存命中率", pct(t.Hit()));
        div();
        note(L"上下文用最近请求的输入和输出总量估算。步骤按本会话完成事件计数，无法从日志精确区分系统提示、技能等各自占用的 Token。");
        end();
    }
    void speedDetails(const Log& log) {
        speedCard(log);
        begin();
        note(L"有起始时间时，从首次推理或回复开始计到请求结束。否则从上个工具或用量事件起算，包含等待。数值含推理输出，无法代表精确的流式解码速度。", 12.5, Sub);
        div();
        note(L"首字延迟读取已完成轮次的 TTFT。端到端速度等于已完成轮次的输出除以总耗时，包含工具等待。未完成首轮时显示 —。", 12.5, Sub);
        end();
        begin();
        heading(L"pulse", L"最近请求", L"输出  /  tok/s");
        div();
        int count = 0;
        for (auto it = log.Samples.rbegin(); it != log.Samples.rend() && count < 18; ++it, ++count)
            item(local(it->At, L"HH:mm:ss") + (it->Wait ? L"  ·  含等待" : L""), num(it->T.Output) + L"  /  " + rate(it->Speed()));
        end();
    }

    void trendPlot(const QuotaPeriod& period, int today) {
        const auto& dates = period.Dates;
        const auto& values = period.Values;
        std::array<Point,7> points{};
        if (!period.Count) {
            c.text(left, y + 15, inner, 17, L"这 7 天暂无额度记录", 13, Dim);
            y += 42;
            return;
        }

        constexpr double offset = 45, spacing = 38.5, top = 14, baseline = 112, chartHeight = 158;
        const double step = dailyScale(period) / 4;
        for (int i = 0; i <= 4; ++i) {
            double level = y + baseline - i * (baseline - top) / 4;
            c.text(left - 2, level - 8.5, 35, 17, pct(step * i), 12, Dim, false, Right);
            c.line(left + 40, level, left + 282, level, i ? 0x313338 : 0x414349, .7);
        }
        for (int i = 0; i < 7; ++i) {
            points[i] = {offset + i * spacing, baseline - (baseline - top) * std::max(0., values[i]) / (4 * step)};
        }
        // Separate continuous ranges so a missing day is never drawn as 0%.
        for (int i = 0; i < 7;) {
            if (values[i] < 0) { ++i; continue; }
            int first = i++;
            while (i < 7 && values[i] >= 0) ++i;
            if (i - first < 2) continue;
            Op path;
            path.kind = Op::Series;
            path.b = {left, y, inner, baseline};
            path.fg = Ink;
            path.bg = 0x3C5598FF;
            path.pen = 2;
            path.points.assign(points.begin() + first, points.begin() + i);
            c.ops.push_back(std::move(path));
        }
        for (int i = 0; i < 7; ++i) {
            const int d = dates[i];
            bool current = d == today, known = values[i] >= 0;
            const double cx = left + points[i].x, cy = y + points[i].y;
            S detail = to_wstring(d / 10000) + L" 年 " + dayLabel(d) + L"  ·  " + (known ? burn(values[i]) : L"暂无记录");
            if (known) {
                const auto& parts = v.QuotaTrend.at(d);
                if (parts.size() > 1) detail += L"\n分段消耗  " + portions(parts);
                if (current) c.ellipse(cx - 7.5, cy - 7.5, 15, 15, 0x405598FF);
                c.ellipse(cx - 3.5, cy - 3.5, 7, 7, current ? Blue : Ink, Card, 1.5);
            }
            c.text(cx - 19, y + baseline + 8, 38, 16, current ? L"今天" : day(d) + L"日", 12, current ? Blue : Dim, current, Center);
            const S label = pct(values[i]);
            c.text(cx - 19, y + baseline + 26, 38, 16, label,
                   std::min(12., 12. * 37 / std::max(1., measure(label, 12, known))),
                   !known ? Dim : current ? Blue : Text, known, Center);
            c.hit(cx - spacing / 2, y, spacing, chartHeight, Noop, 0, detail, L"", 0x105598FF);
        }
        y += chartHeight;
        if (period.Count < 7 || period.Split) {
            y += 7;
            if (period.Count < 7) c.text(left, y, 124, 16, L"— 暂无记录", 12, Dim);
            c.text(left + 126, y, inner - 126, 16, period.Split ? L"重置日分段合计" :
                   L"已记录 " + to_wstring(period.Count) + L" / 7 天", 12, Dim, false, Right);
            y += 16;
        }
    }
    void trendSection(const QuotaPeriod& period, int today) {
        const bool open = state.trend;
        c.rect(left, y, inner, 31, 0x272B33, 8);
        c.hit(left, y, inner, 31, ToggleTrend, 0, L"", L"", 0x303846);
        c.icon(left + 10, y + 7.5, 16, L"trend", Blue);
        c.text(left + 33, y, inner - 93, 31, L"7 天消耗趋势", 13, Text, true);
        c.text(right - 61, y, 32, 31, open ? L"收起" : L"展开", 12, Blue, false, Right);
        c.icon(right - 26, y + 7.5, 16, open ? L"up" : L"down", Blue);
        y += 31;
        if (!open) return;
        y += 10;
        const int start = period.Dates.front(), finish = period.Dates.back();
        c.rect(left, y, 112, 28, Base, 9);
        for (int i = 0; i < 2; ++i) {
            bool chosen = state.previous == (i == 1);
            const double x = left + (i ? 64 : 2), w = i ? 46 : 62;
            if (chosen) c.rect(x, y + 2, w, 24, 0x273C5B, 8);
            c.hit(x, y + 2, w, 24, SwitchWeek, i, i ? L"上周一至周日" : L"含今天的近 7 天");
            c.text(x, y + 2, w, 24, i ? L"上周" : L"近 7 天", 12, chosen ? Blue : Sub, false, Center);
        }
        c.text(left + 115, y, inner - 115, 28, month(start) + L"/" + day(start) + L" – " +
               month(finish) + L"/" + day(finish), 12, Dim, false, Right);
        y += 34;
        trendPlot(period, today);
    }

    void quotaDetails() {
        quotaCard();
        begin();
        const int today = v.Date ? v.Date : LocalDate(now / 1000);
        const QuotaPeriod period(v.QuotaTrend, today, state.trend && state.previous);
        const double scale = dailyScale(period);
        heading(L"cal", L"每日额度消耗", scale > 100 ? L"满格 " + pct(scale) : L"占周额度比例", Dim);
        y += 10;
        trendSection(period, today);
        if (period.Count) {
            div(9);
            for (int i = 6; i >= 0; --i) {
                const int date = period.Dates[i];
                const double value = period.Values[i];
                S label = date == today ? L"今天" : dayLabel(date);
                if (value < 0) item(label, L"—", Dim);
                else {
                    const auto& parts = v.QuotaTrend.at(date);
                    if (parts.size() > 1) label += L"  ·  " + portions(parts);
                    item(label, pct(value));
                    c.bar(left, y + 3, inner, 5, value * 100 / scale, value > 100. / 7 ? Amber : Ink);
                    y += 16;
                }
                if (i == 6) {
                    item(L"日均消耗  ·  " + to_wstring(period.Count) + L" 天有记录", pct(period.Mean), Blue);
                    div(6);
                }
            }
            y += 8;
            note(L"按本地日期汇总周额度增量。重置日合计各段，日均只计有记录的日期，含已记录的 0%。");
        } else if (!state.trend) note(L"近 7 天暂无额度记录。");
        end();
        begin();
        heading(L"clock", L"重置时间", L"本地时间");
        div();
        if (v.Quota) {
            for (const auto& limit : v.Quota->Values)
                item(limitName(limit.Minutes), limit.Reset > 0 ? local(limit.Reset * 1000, L"MM/dd  HH:mm") : L"—");
            item(L"记录时间", local(v.Quota->At, L"MM/dd  HH:mm:ss"));
        }
        y += 10;
        note(L"显示同账号最近一次 Codex 额度快照。窗口到期后等待下一次上报，不自动推算为满额。缺少额度数据时显示「-」。");
        y += 6;
        note(L"预计耗尽按本机同账号本周期最近 24 小时内的消耗速度推算。记录不足 2 小时或超过 3 小时未更新时暂停预测。");
        end();
        begin();
        const bool identified = v.Current->KnownAccount();
        heading(L"token", identified ? L"本机账号总量" : L"本机用量", identified ? L"全部对话" : L"仅本会话", Dim);
        div();
        item(L"今日", num(v.Account[UsageToday].Sum.Total()) + L" tokens");
        item(L"本月", num(v.Account[UsageMonth].Sum.Total()) + L" tokens");
        y += 8;
        note(identified ? L"含本机同账号的其他对话、归档、命令行和子任务。与单条对话的用量分开统计。" :
             L"缺少账号标识，仅统计本会话。");
        end();
    }
    void setting(Action action, const S& label, const S& value, const S& hint) {
        c.hit(left, y, inner, 33, action, 0, hint);
        c.text(left + 1, y, inner - 68, 33, label, 13, action == ExitApp ? 0xFDA4A4 : Text);
        if (action == ExitApp) c.icon(right - 17, y + 8.5, 16, L"close", Sub);
        else c.text(right - 65, y, 64, 33, value, 13, Blue, false, Right);
        y += 33;
    }
    void settings() {
        begin();
        heading(L"target", L"停靠位置", state.follow ? L"自动对齐" : L"可拖动", Dim);
        div();
        const int selected = state.follow ? 0 : state.bottom ? 2 : 1;
        constexpr Action actions[] = {SelectInline, SelectSide, SelectBottom};
        constexpr const wchar_t* labels[] = {L"模型栏左侧", L"窗口右侧", L"窗口底部"};
        constexpr const wchar_t* hints[] = {L"对齐模型选择栏左侧", L"靠近右边缘", L"靠近底部中央"};
        for (int i = 0; i < 3; ++i) {
            const double w = inner / 3, x = left + i * w;
            if (selected == i) c.rect(x, y, w, 33, 0x29364A, 8);
            c.hit(x, y, w, 33, actions[i], 0, hints[i]);
            c.text(x + 10, y, w - 14, 33, labels[i], 13, selected == i ? Blue : Sub, true);
        }
        y += 43;
        note(state.follow ? L"图标紧靠模型栏左侧。空间不足时会缩小间距，无法定位时暂时隐藏，恢复后自动归位。"
                          : L"收起后可拖动状态条，位置会自动保存。");
        end();
        begin();
        setting(Pin, L"展开后保持打开", state.pinned ? L"开" : L"关", L"切换固定状态");
        div(6);
        setting(ToggleCodex, L"随 Codex 启动", !state.withCodex ? L"未确认" : *state.withCodex ? L"开" : L"关",
                L"打开 Codex 时自动启动仪表盘");
        div(6);
        setting(ToggleLogin, L"登录 Windows 后启动", state.login ? L"开" : L"关", L"仅控制 Codex Pulse");
        div(6);
        setting(ExitApp, L"退出 Codex Pulse", L"", L"关闭面板并退出后台进程");
        end();
        begin();
        heading(L"info", L"本机统计", L"v3.0.2", Dim);
        div();
        note(L"根据本机 Codex 桌面日志中的窗口和对话编号匹配会话记录。不读取凭据，不向网络发送数据。", 12.5, Sub);
        y += 10;
        note(L"悬停查看数据，右键图标可打开总览和设置。随 Codex 静默启动，不显示托盘图标。");
        end();
    }
    void empty() {
        begin();
        heading(L"pulse", v.Desktop ? L"等待当前对话" : L"等待会话数据", L"");
        c.ellipse(right - 7, y - 13, 7, 7, Blue);
        y += 12;
        note(v.Desktop ? L"当前对话还没有匹配到本机记录。匹配后会自动显示模型和用量。" : L"尚无本机会话记录。");
        end();
        if (!v.Choices.empty()) {
            more(0, y, 76, 21, L"选择会话", 1, L"手动选择会话");
            y += 21;
        }
        link();
    }
    double draw() {
        if (state.page == 7) y = routes(c, v, state, now);
        else if (state.page == 4) settings();
        else if (state.page == 1) sessions();
        else if (!v.Current) empty();
        else {
            const Log& log = *v.Current;
            switch (state.page) {
            case 2: usage(log); break;
            case 3: contextDetails(log); break;
            case 5: speedDetails(log); break;
            case 6: quotaDetails(); break;
            default:
                link();
                speedCard(log);
                usageCard(log);
                quotaCard();
                contextCard(log);
                break;
            }
        }
        if (v.Errors > 0) {
            y += 4;
            y += c.note(4, y, width - 8, to_wstring(v.Errors) + L" 条记录或文件暂时无法读取，统计可能不完整。", 12, Amber);
            y += 8;
        }
        return y;
    }
};
} // namespace

double body(Canvas& c, const View& v, const State& s, int64_t nowMs) {
    c.width = width;
    c.height = Pages{c, v, s, nowMs}.draw();
    return c.height;
}
} // namespace pulse::ui
