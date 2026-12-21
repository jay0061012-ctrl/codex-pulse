#include "ui.hpp"

#include <cwctype>

namespace pulse::ui {
namespace {

S modeName(const ModelChoice& choice) {
    switch (choice.Mode) {
    case RunMode::Persistent: return L"Persistent";
    case RunMode::Ultra: return L"Ultra";
    case RunMode::Standard: return L"标准";
    default: return L"未知";
    }
}

S fixedEffort(const ModelChoice& choice) {
    if (choice.Mode == RunMode::Persistent) return L"不适用";
    if (choice.Effort.empty()) return L"未知";
    if (choice.Effort == L"xhigh") return L"XHigh";
    S label = choice.Effort;
    label.front() = std::towupper(label.front());
    return label;
}

S choiceLabel(const ModelChoice& choice) {
    S result = choice.Model.empty() ? L"型号未知" : model(choice.Model);
    if (choice.Mode != RunMode::Unknown || choice.Effort.empty())
        result += L"  ·  " + modeName(choice);
    if (!choice.Effort.empty()) result += L"  ·  " + fixedEffort(choice);
    return result;
}

S modeChange(const ModelChoice& choice) {
    if (choice.Mode == RunMode::Unknown && !choice.Effort.empty())
        return L"固定强度 " + fixedEffort(choice);
    return modeName(choice);
}

Color routeTone(const RouteCheck& check) {
    if (check.Alert()) return Red;
    if (check.Turn.Change) return Amber;
    return check.Verified() ? Green : Dim;
}

S difference(const RouteCheck& check) {
    const auto& turn = check.Turn;
    if (turn.Redirected) {
        if (turn.From.Model.empty() || turn.To.Model.empty()) return L"本轮记录了路由变更";
        return model(turn.From.Model) + L"  →  " + model(turn.To.Model);
    }
    const auto& target = check.Target;
    S lines;
    auto add = [&](const S& key, const S& before, const S& after) {
        if (!lines.empty()) lines += L"\n";
        lines += key + L"  " + before + L"  →  " + after;
    };
    if (check.ModelDifference.Known())
        add(L"模型", model(target.Model.empty() ? turn.FirstReply.Model : target.Model),
            model(check.ModelDifference.Model));
    if (check.ModeDifference.Known())
        add(L"模式", modeChange(target), modeChange(check.ModeDifference));
    if (check.EffortDifference.Known())
        add(L"强度", fixedEffort(target), fixedEffort(check.EffortDifference));
    return lines;
}

// History participates in the detail filters. Only the current turn and
// agents still running can affect the summary and the fourth icon.
struct AgentCounts {
    int live = 0, current = 0, all = 0, pending = 0, differences = 0, activeAlerts = 0;
    bool activeStamp = false;
    explicit AgentCounts(const View& v) {
        for (const auto& a : v.Agents) {
            ++all;
            if (a.Running) ++live;
            if (a.Pending()) ++pending;
            if (a.Check.HasDifference()) ++differences;
            if (!a.Current && !a.Running) continue;
            ++current;
            if (a.Check.Alert()) ++activeAlerts;
            if (a.Check.Turn.Change) activeStamp = true;
        }
    }
};

struct Summary {
    S label;
    Color tone;
};

Summary summary(const View& v, const AgentCounts& n, const RouteCheck& main) {
    if (v.Current && main.Alert()) return {main.Status(), Red};
    if (n.activeAlerts) return {std::to_wstring(n.activeAlerts) + L" 个子代理有差异", Red};
    if (v.Current && main.Turn.Change) return {L"后端指纹变化", Amber};
    if (n.activeStamp) return {L"子代理指纹变化", Amber};
    if (v.PreferenceDiffers()) return {L"预检 · 固定值不同", Amber};
    if (n.pending) return {std::to_wstring(n.pending) + L" 个子代理待核对", Blue};
    if (!v.Current) return {L"等待对话", Sub};
    return {main.Status(), main.Verified() ? Green : Sub};
}

struct RoutePage {
    Canvas& c;
    const View& v;
    const State& state;
    double y = 0;
    static constexpr double inset = 16;
    static constexpr int pageSize = 8;
    double span() const { return c.width - inset * 2; }

    size_t begin() {
        const size_t tile = c.tile(0, y, c.width);
        y += 12;
        return tile;
    }

    void finish(size_t tile) {
        y += 12;
        c.end(tile, y);
        y += 8;
    }

    void heading(const S& icon, const S& name, const S& status, Color tone, bool emphasize = false) {
        c.icon(inset, y + 1.5, 16, icon);
        c.text(inset + 24, y, 108, 19.5, name, 14, Text, true);
        c.text(inset + 132, y, span() - 132, 19.5, status, 12, tone, emphasize, Right);
        y += 19.5;
    }

    void divider(double gap) {
        y += gap;
        c.line(inset, y + .5, inset + span(), y + .5);
        y += gap + 1;
    }

    void note(const S& label, Color color, double top = 3) {
        y += top;
        y += c.note(inset, y, span(), label, 12, color);
    }

    void evidence(const S& title, const S& value, Color color = Text, bool alias = false) {
        const double area = std::min({202.0, span() - measure(title, 12) - 8, measure(value, 12, true) + 4});
        const double start = inset + span() - area;
        c.text(inset, y, span() - area - 4, 22, title, 12, Sub);
        c.text(start, y, area, 22, value, 12, color, true, Right);
        S tip = value;
        if (alias) tip += L"\nPersistent 模式在请求记录中写作 disabled，固定思考强度不适用。";
        c.hit(start, y, area, 22, Noop, 0, tip, L"", None);
        y += 22;
    }

    void choice(const S& title, const ModelChoice& value) {
        const bool known = value.Known();
        evidence(title, known ? choiceLabel(value) : L"未读到", known ? Text : Dim, value.PersistentAlias);
    }

    void configuration(const S& title, const ModelChoice& current, const ModelChoice& target,
                       Color mismatch = Red, bool picker = false) {
        evidence(title, current.Model.empty() ? L"未读到" : model(current.Model),
                 current.Model.empty() ? Dim : target.ModelDiffers(current) ? mismatch : Text);
        evidence(L"运行模式", modeName(current),
                 target.ModeDiffers(current) ? mismatch : current.Mode == RunMode::Unknown ? Dim : Blue,
                 current.PersistentAlias);
        evidence(picker ? L"当前思考强度" : L"本轮思考强度", fixedEffort(current),
                 target.EffortDiffers(current) ? mismatch : current.Effort.empty() ? Dim : Text);
    }

    void details(const RouteCheck& check, bool child) {
        const auto& turn = check.Turn;
        const ModelChoice config = turn.Config();
        if (turn.Applied.Known() && turn.Applied.Differs(turn.Context))
            choice(L"会话设置", turn.Applied);
        configuration(L"本轮模型", config, check.Target);
        if (turn.Update.ModeDiffers(config))
            evidence(L"请求模式", modeChange(turn.Update), Red, turn.Update.PersistentAlias);
        if (turn.Update.EffortDiffers(config))
            evidence(L"请求强度", fixedEffort(turn.Update), Red);

        S label = L"响应模型";
        if (!child && turn.Responses > 0) label += L"  × " + std::to_wstring(turn.Responses);
        const S reply = !turn.Reply.Model.empty() ? model(turn.Reply.Model) :
            turn.Unlabelled > 0 ? L"型号未知" : L"等待响应";
        evidence(label, reply, turn.Reply.Model.empty() ? Dim : check.Target.ModelDiffers(turn.Reply) ? Red : Text);
        if (turn.Fingerprint.empty()) {
            evidence(L"后端指纹", turn.Responses || turn.Unlabelled ? L"本机记录未提供" : L"等待响应", Dim);
        } else {
            S prefix = !turn.Compared ? L"首次  ·  " : turn.Change ? L"" : L"一致  ·  ";
            evidence(L"后端指纹", prefix + turn.Fingerprint, turn.Change ? Amber : Text);
        }
        if (turn.Change) {
            const auto& change = *turn.Change;
            note(local(change.At, L"HH:mm:ss") + L"  指纹变化  " + change.From + L"  →  " + change.To, Amber);
        }
        if (check.Alert()) note(difference(check), Red);
        if (turn.OtherReply.Known()) note(L"本轮有多种响应型号，上方显示最近一次。", Amber);
    }

    void guardButton(double x, double width, const S& title, Action action, const ModelChoice& source) {
        const bool clear = action == ClearGuard;
        c.rect(x, y, width, 30, 0x233045, 8);
        c.hit(x, y, width, 30, action, 0, clear ? title : title + L" · " + choiceLabel(source));
        c.text(x + 10, y, width - 36, 30, title, 12, Blue, true);
        c.icon(x + width - 24, y + 8, 14, clear ? L"close" : L"pin", Blue);
    }

    void preference() {
        const bool guarded = !v.Guard.Model.empty(), differs = v.PreferenceDiffers();
        const auto tile = begin();
        const bool manual = v.ManualEffort && guarded && !differs && v.Guard.EffortDiffers(v.Picker);
        heading(L"target", L"发送前检查", differs ? L"固定值不同" : manual ? L"已手动调整" : guarded ? L"已固定" : L"自动核对",
                differs ? Amber : Blue);
        divider(7);
        configuration(L"当前模型", v.Picker, v.Guard, manual ? Text : Amber, true);
        if (guarded) choice(L"全局固定值", v.Guard);
        if (differs) note(L"固定值仅用于发送前提醒，不影响本轮核对。", Amber);
        if (manual) note(L"本对话按你选择的强度核对，全局固定值保留。", Sub);
        const ModelChoice source = v.Picker.Model.empty() && v.Current ? v.Current->Route.Config() : v.Picker;
        if (guarded || !source.Model.empty()) {
            const bool modelOnly = source.Mode == RunMode::Unknown;
            y += 8;
            if (guarded && (differs || manual) && !source.Model.empty()) {
                const double half = (span() - 6) / 2;
                guardButton(inset, half, modelOnly ? L"仅固定当前模型" : L"按当前选择固定", SetGuard, source);
                guardButton(inset + half + 6, half, L"取消固定", ClearGuard, source);
            } else if (guarded) {
                guardButton(inset, span(), L"取消固定", ClearGuard, source);
            } else {
                guardButton(inset, span(), modelOnly ? L"仅固定模型" : L"固定当前配置", SetGuard, source);
            }
            y += 30;
            if (!guarded && v.Picker.Model.empty()) note(L"当前按钮不可读，将采用本轮配置。", Dim, 5);
        }
        finish(tile);
    }

    void mainTurn() {
        const auto tile = begin();
        const auto check = v.MainRoute();
        heading(L"route", L"主会话", check.Status(), routeTone(check), true);
        divider(7);
        if (v.Before.Known()) choice(L"发送前快照", v.Before);
        details(check, false);
        if (!check.Turn.Change && v.Current->PreviousChange) {
            const auto& past = *v.Current->PreviousChange;
            note(L"此前指纹变化  " + local(past.At, L"MM/dd HH:mm:ss") + L"  ·  " + model(past.Model)
                 + L"\n" + past.From + L"  →  " + past.To, Sub, 6);
        }
        if (v.Current->PreviousIssue) {
            const RouteCheck past(*v.Current->PreviousIssue, ModelChoice::Empty);
            note(L"此前差异  " + local(past.Turn.Started, L"MM/dd HH:mm") + L"  ·  " + difference(past), Amber, 6);
        }
        finish(tile);
    }

    void agentRow(const AgentRoute& agent) {
        divider(8);
        const RouteCheck& check = agent.Check;
        const S label = agent.State + L"  ·  " + check.Status();
        const double rightWidth = std::min(span() - 55, measure(label, 12) + 4);
        const double leftWidth = span() - rightWidth - 5;
        c.hit(inset, y, leftWidth, 18, Noop, 0, agent.Path + L"\n" + agent.Id, L"", None);
        c.text(inset, y, leftWidth, 18, agent.Name(), 13, Text, true);
        c.text(inset + span() - rightWidth, y, rightWidth, 18, label, 12, routeTone(check), false, Right);
        y += 21;
        choice(agent.Resumed ? L"首次派发" : L"派发配置", agent.Dispatch);
        details(check, true);
    }

    void pageButton(double x, int target, int pages, const S& title) {
        const bool enabled = target >= 0 && target < pages;
        const Color tone = enabled ? Blue : 0x445876;
        if (enabled) c.hit(x, y, 59, 21, AgentPage, target, title + L"子代理");
        c.text(x + 3, y, 38, 21, title, 12, tone, true);
        c.icon(x + 42, y + 4, 13, L"right", tone);
    }

    void agents() {
        const auto tile = begin();
        const AgentCounts n(v);
        heading(L"chat", L"子代理", std::to_wstring(n.live) + L" 个运行中", n.live ? Green : Dim);
        y += 10;
        const int filter = std::clamp(state.filter, 0, 3);
        const int counts[] = {n.current, n.all, n.differences, n.pending};
        const wchar_t* names[] = {L"本轮 ", L"全部 ", L"差异 ", L"待核对 "};
        const double width = span() / 4;
        double x = inset;
        for (int index : {0, 1, 3, 2}) {
            const S label = names[index] + std::to_wstring(counts[index]);
            const bool selected = index == filter;
            if (selected) c.rect(x, y, width, 28, 0x28364B, 8);
            c.hit(x, y, width, 28, FilterAgent, index, L"子代理筛选 · " + label);
            c.text(x + 1, y, width - 2, 28, label, 12, selected ? Blue : Sub, true, Center);
            x += width;
        }
        y += 28;
        const int count = counts[filter], pages = (count + pageSize - 1) / pageSize;
        const int page = std::clamp(state.agentPage, 0, std::max(0, pages - 1));
        if (pages > 1) {
            y += 6;
            c.text(inset, y, span() - 126, 21, L"第 " + std::to_wstring(page + 1)
                   + L" / " + std::to_wstring(pages) + L" 页", 12, Dim);
            pageButton(inset + span() - 126, page - 1, pages, L"上一页");
            pageButton(inset + span() - 59, page + 1, pages, L"下一页");
            y += 21;
        }
        if (count == 0) {
            note(filter == 2 ? L"没有检测到差异。" : filter == 3 ? L"本轮没有待核对的子代理。" :
                 filter == 0 && n.all ? L"本轮暂无子代理，可在「全部」查看之前的任务。" :
                 L"暂无子代理记录。", Dim, 10);
        } else {
            // Don't construct a filtered copy of the agent data. Emit only
            // the selected eight rows, even for very large session trees.
            int skip = page * pageSize, remaining = pageSize;
            for (const auto& agent : v.Agents) {
                if ((filter == 0 && !agent.Current && !agent.Running) ||
                    (filter == 2 && !agent.Check.HasDifference()) || (filter == 3 && !agent.Pending()))
                    continue;
                if (skip > 0) { --skip; continue; }
                agentRow(agent);
                if (--remaining == 0) break;
            }
        }
        finish(tile);
    }
};

} // namespace

double routes(Canvas& c, const View& v, const State& s, int64_t /*nowMs*/) {
    RoutePage page{c, v, s};
    page.preference();
    if (!v.Current) {
        const auto tile = page.begin();
        page.note(L"等待当前对话的本机记录。", Dim, 0);
        page.finish(tile);
    } else {
        page.mainTurn();
        page.agents();
        page.y += 2;
        page.y += c.note(4, page.y, c.width - 8,
            L"型号按本机记录核对，模式和强度来自配置。后端指纹只反映配置，无法独立验证模型身份或阻止改派。") + 10;
    }
    return page.y;
}

double routeLink(Canvas& c, const View& v, double x, double y, double w, bool hover) {
    const AgentCounts n(v);
    const auto main = v.Current ? v.MainRoute() : RouteCheck{};
    const Summary status = summary(v, n, main);
    const bool red = status.tone == Red;
    const double h = hover ? 77 : 38;
    c.rect(x, y, w, h, red ? RedBg : hover ? Muted : Card, 8);
    if (!hover) c.hit(x, y, w, h, Go, 7, L"查看模型路由与子代理");
    const double px = hover ? 9 : 12, py = hover ? 8 : 10;
    const double left = x + px, top = y + py, inner = w - 2 * px;
    const double labelWidth = hover ? 64 : 112;
    c.icon(left, top + 1, 16, red ? L"warning" : L"route", red ? Red : Blue);
    c.text(left + 22, top, labelWidth, 18, hover ? L"模型路由" : L"模型路由与子代理", 13, Text, true);
    c.text(left + 22 + labelWidth, top, inner - 22 - labelWidth - (hover ? 0 : 17),
           18, status.label, 12, status.tone, true, Right);
    if (hover) {
        const auto config = main.Turn.Config();
        const double col = inner / 3;
        const S keys[] = {L"运行模式", L"固定思考强度", L"子代理运行中"};
        const S values[] = {modeName(config), fixedEffort(config),
                            std::to_wstring(n.live) + L" / " + std::to_wstring(n.current)};
        for (int i = 0; i < 3; ++i) {
            c.text(left + col * i, top + 26, col, 16, keys[i], 12, Dim);
            c.text(left + col * i, top + 44, col, 18, values[i], 13, Text, true);
        }
    } else {
        c.icon(left + inner - 13, top + 2.5, 13, L"right", status.tone);
    }
    return h;
}

S noticeText(const View& v) {
    const AgentRoute* agent = nullptr;
    if (const auto issue = v.PrimaryIssue(agent)) {
        const S who = agent ? L"子代理 " + agent->Name() : L"主会话";
        if (issue->Alert()) return who + L" · " + issue->Status() + L"\n" + difference(*issue);
        if (issue->Turn.Change) {
            const auto& change = *issue->Turn.Change;
            return who + L" · " + model(change.Model) + L"\n" + change.From + L"  →  " + change.To;
        }
    }
    if (v.PreferenceDiffers())
        return L"全局固定值 " + choiceLabel(v.Guard) + L"\n当前选择 " + choiceLabel(v.Picker);
    return {};
}

double notice(Canvas& c, const View& v) {
    const bool alert = v.Alert(), stamp = !alert && v.FingerprintChanged();
    const Color tone = alert ? Red : Amber;
    const auto tile = c.tile(0, 0, c.width, Card, 12);
    c.icon(15, 14.5, 16, alert || stamp ? L"warning" : L"target", tone);
    c.text(37, 13, 117, 19, alert ? L"路由检测" : stamp ? L"后端指纹变化" : L"发送前提醒",
           14, tone, true);
    c.text(154, 13, c.width - 169, 19, alert ? L"悬停叹号查看模型路由" :
           stamp ? L"无法据此判断是否换模" : L"当前选择与固定值不同", 12, Sub, false, Right);
    const double height = 38 + c.note(15, 38, c.width - 30, noticeText(v), 13, Text) + 13;
    c.end(tile, height);
    c.rect(0, 0, c.width, height, None, 12, alert ? 0x884A52 : 0x795832);
    return height;
}

} // namespace pulse::ui
