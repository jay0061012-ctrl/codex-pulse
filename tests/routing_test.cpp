#include "../metrics.hpp"
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace pulse;
using namespace std::string_literals;
const std::wstring A = L"gpt-6.3-astra", B = L"gpt-6.2-sol";
const ModelChoice normal{A, L"max"}, persistent{A, L"persistent"};

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::string line(const std::string& kind, const std::string& fields, const std::string& time = "01:00:00") {
    return R"({"timestamp":"2026-12-21T)" + time + R"(.000Z","type":")" + kind + R"(","payload":{)" + fields + "}}";
}
std::string event(const std::string& type, const std::string& data, const std::string& time = "01:00:00") {
    return line("event_msg", "\"type\":\"" + type + "\"," + data, time);
}
std::string usage(const std::string& id, const std::string& stamp = "", const std::string& model = "gpt-6.3-astra",
                  const std::string& thread = "one", const std::string& turn = "t", const std::string& at = "01:00:00") {
    std::string fields = "\"model\":\"" + model + "\",\"response_id\":\"" + id + "\"";
    if (!thread.empty()) fields += ",\"thread_id\":\"" + thread + "\"";
    if (!turn.empty()) fields += ",\"turn_id\":\"" + turn + "\"";
    if (!stamp.empty()) fields += ",\"system_fingerprint\":\"" + stamp + "\"";
    return line("token_usage_record", fields + R"(,"usage":{"output_tokens":12})", at);
}
const std::string start = event("task_started", R"("turn_id":"t")");
const std::string ctx = line("turn_context", R"("turn_id":"t","model":"gpt-6.3-astra","effort":"max")");

void turnEvidence() {
    Log log;
    log.Id = L"one";
    const auto settings = event("thread_settings_applied",
        R"("thread_id":"one","thread_settings":{"model":"gpt-6.3-astra","reasoning_effort":"max"})");
    log.Line(settings);
    log.Line(start);
    log.Line(ctx);
    auto route = [&]() { return RouteCheck(log.Route, {}); };
    check(log.Route.Applied.Same(normal) && !route().Verified() && !route().Alert(), "pending settings");
    log.Line(usage("a"));
    auto snapshot = log.Snapshot();
    log.Line(usage("a", "", "gpt-6.2-sol"));
    log.Line(usage("b", "", "gpt-6.2-sol", "other"));
    log.Line(usage("c", "", "gpt-6.2-sol", "one", "old"));
    log.Line(line("turn_context", R"("turn_id":"old","model":"gpt-6.2-sol")"));
    log.Line(event("turn_aborted", R"("turn_id":"old")"));
    check(log.Running && log.Route.Responses == 1 && log.Model == A && route().Verified(), "late/duplicate/foreign evidence");
    log.Line(usage("d", "", "gpt-6.2-sol"));
    log.Line(usage("e"));
    check(route().ModelDifference.Model == B && log.Route.Reply.Model == A &&
          snapshot->Route.Responses == 1, "temporary model change and independent snapshot");
    log.Line(start);
    check(!route().Alert() && !route().Verified() && log.PreviousIssue &&
          log.PreviousIssue->OtherReply.Model == B, "previous discrepancy retained");
    log.Line(line("turn_context", R"("turn_id":"t","model":"gpt-6.2-sol","effort":"max")"));
    log.Line(settings);
    check(route().Target.Model == A && route().ModelDifference.Model == B, "applied vs context");
    log.Line(start);
    log.Line(ctx);
    log.Line(line("response_item", R"("type":"configuration_update","reasoning":{"effort":"high"})"));
    check(route().Status() == L"强度不符", "configuration update");
    log.Line(start);
    log.Line(ctx);
    log.Line(usage("f", "", ""));
    log.Line(usage("g"));
    check(!route().Verified() && !route().Alert() && route().Status() == L"响应缺少型号", "incomplete evidence");
    log.Line(event("turn_aborted", R"("turn_id":"t")"));
    check(!log.Running && log.EndState == L"已中断", "aborted turn");
}

void fingerprints() {
    auto log = std::make_shared<Log>();
    log->Id = L"one";
    log->Line(usage("before", "fp_before"));
    check(log->Route.Fingerprint.empty(), "no fingerprint before turn");
    log->Line(start);
    log->Line(line("turn_context", R"("turn_id":"t","model":"gpt-6.3-astra","system_fingerprint":"config")"));
    log->Line(line("response_item", R"("type":"message","content":[{"text":"{\"system_fingerprint\":\"fp_text\"}"}])"));
    check(log->Route.Fingerprint.empty(), "transcript text and configuration ignored");
    for (const auto& record : {
             usage("missing"), usage("space", "fp bad"), usage("bad", "fp/foo"), usage("long", std::string(97, 'a')),
             usage("unknown", "fp_unknown", ""), usage("", "fp_anonymous"),
             usage("thread", "fp_thread", "gpt-6.3-astra", ""), usage("turn", "fp_turn", "gpt-6.3-astra", "one", ""),
             line("token_usage_record", R"("thread_id":"one","turn_id":"t","response_id":"nested","model":"gpt-6.3-astra","usage":{"system_fingerprint":"fp_nested","output_tokens":12})"),
             line("token_usage_record", R"("thread_id":"one","turn_id":"t","response_id":"null","model":"gpt-6.3-astra","system_fingerprint":null,"usage":{"output_tokens":12})")}) {
        log->Line(record);
        check(log->Route.Fingerprint.empty() && !log->Route.Compared && !log->Route.Change, "fingerprint attribution and format");
    }
    log->Line(start);
    log->Line(ctx);
    log->Line(usage("first", "fp_A"));
    check(!log->Route.Compared && !log->Route.Change && log->Route.Fingerprint == L"fp_A", "baseline");
    log->Line(usage("first", "fp_B"));
    log->Line(usage("foreign", "fp_B", "gpt-6.3-astra", "other"));
    log->Line(usage("late", "fp_B", "gpt-6.3-astra", "one", "old"));
    log->Line(usage("same", "fp_A"));
    check(log->Route.Compared && !log->Route.Change && log->Route.Responses == 2, "fingerprint deduplication");
    auto stable = log->Snapshot();
    log->Line(usage("second", "fp_B", "gpt-6.3-astra", "one", "t", "01:00:02"));
    auto switched = log->Snapshot();
    log->Line(usage("back", "fp_A", "gpt-6.3-astra", "one", "t", "01:00:03"));
    const auto change = log->Route.Change;
    check(change && change->From == L"fp_A" && change->To == L"fp_B" && change->At == log->Started + 2000 &&
          !stable->Route.Change && switched->Route.Fingerprint == L"fp_B" && log->Route.Fingerprint == L"fp_A",
          "first fingerprint transition and snapshot isolation");
    log->Line(usage("absent"));
    check(log->Route.Change && !log->Route.Compared && log->Route.Fingerprint.empty(), "missing most recent stamp");
    View v;
    v.Current = log;
    const AgentRoute* owner = nullptr;
    auto issue = v.PrimaryIssue(owner);
    check(!owner && issue && issue->Verified() && issue->HasDifference() && issue->Priority() == 1 &&
          v.FingerprintChanged() && !v.Alert() && issue->Status() == L"指纹变化" &&
          issue->NoticeTime(0) == change->At, "fingerprint evidence independent of model identity");
    Log child;
    child.Id = L"worker";
    child.ParentId = log->Id;
    child.Child = true;
    child.Line(event("task_started", R"("turn_id":"c","root_turn_id":"t")"));
    child.Line(usage("first", "fp_X", "gpt-6.3-astra", "worker", "c"));
    child.Line(usage("second", "fp_Y", "gpt-6.3-astra", "worker", "c"));
    View children;
    children.Current = stable;
    children.CollectAgents(*stable, {&child}, log->At);
    issue = children.PrimaryIssue(owner);
    check(issue && owner && owner->Id == L"worker" && !owner->Pending() && !children.Alert() &&
          children.FingerprintChanged() && issue->Turn.Change->From == L"fp_X", "child baseline isolated");
    child.Running = false;
    child.Route.Root = L"previous";
    children.CollectAgents(*stable, {&child}, log->At);
    check(!children.PrimaryIssue(owner) && !owner && !children.FingerprintChanged() &&
          children.Agents.size() == 1 && children.Agents.front().Check.HasDifference(), "old child evidence stays local");
    child.Route.Root = L"t";
    child.Line(usage("third", "fp_Z", "gpt-6.2-sol", "worker", "c"));
    v.CollectAgents(*log, {&child}, log->At);
    issue = v.PrimaryIssue(owner);
    check(v.Alert() && owner && issue && issue->ModelDifference.Model == B && issue->Priority() == 3,
          "child model warning supersedes fingerprint warning");
    log->Line(event("model_reroute", R"("turn_id":"t","thread_id":"one","from_model":"gpt-6.3-astra","to_model":"gpt-6.2-sol")",
                    "01:03:00"));
    issue = v.PrimaryIssue(owner);
    check(!owner && issue && issue->Priority() == 4 && issue->NoticeTime(log->At) == log->Started + 180000,
          "explicit reroute priority and own timestamp");
    log->Line(event("task_started", R"("turn_id":"next")"));
    check(log->PreviousChange && log->PreviousChange->From == L"fp_A" && !log->Route.Change, "change stored across turns");
    log->Line(usage("next", "fp_C", "gpt-6.3-astra", "one", "next"));
    check(log->Route.Compared && log->Route.Change && log->Route.Change->From == L"fp_A", "same model across turns");
    log->Line(event("task_started", R"("turn_id":"next2")"));
    log->Line(usage("new", "fp_D", "gpt-6.2-sol", "one", "next2"));
    check(!log->Route.Compared && !log->Route.Change, "different model resets baseline");
    log->Line(usage("anonymous", "irrelevant", "gpt-6.3-astra", "", "next2"));
    log->Line(usage("reset", "fp_E", "gpt-6.2-sol", "one", "next2"));
    check(log->Route.Change && log->Route.Change->From == L"fp_D", "unattributed response preserves baseline");
}

void modesAndPicker() {
    const auto a = ModelChoice::ParsePicker(L"GPT-6.3 Astra \u00a0 Max");
    const auto b = ModelChoice::ParsePicker(L"GPT-6.2 Sol · Extra high");
    check(a.Same(normal) && b.Model == B && b.Effort == L"xhigh", "picker normalization");
    check(ModelChoice::ParsePicker(L"gpt-6.3-astra | 最高").Same(normal) &&
          ModelChoice::ParsePicker(L"GPT-6.2 Sol • 极高").Same(b) &&
          ModelChoice::ParsePicker(L" GPT-6.2 Sol / extra-high ").Same(b), "localized presets");
    for (const auto* bad : {L"Choose model", L"GPT-6.2 Sol · unknown", L"GPT-6.2 Extra", L"GPT-6.2 Sol ·",
                            L"GPT-6..3", L"GPT-x", L"GPT-6.2 Sol · Max other", L"GPT-6.3/disabled"})
        check(!ModelChoice::ParsePicker(bad).Known(), "invalid label accepted");
    const auto wire = ModelChoice::FromRequest(A, L"disabled");
    check(wire.PersistentAlias && wire.Same(persistent) && wire.Effort.empty() &&
          ModelChoice::ParsePicker(L"GPT-6.3 Astra · Persistent").Same(wire) &&
          !ModelChoice(A, L"disabled").Same(wire), "request-only Persistent alias");
    Log log;
    log.Id = L"one";
    log.Line(start);
    log.Line(line("turn_context", R"("turn_id":"t","model":"gpt-6.3-astra","effort":"persistent")"));
    log.Line(event("thread_settings_applied",
        R"("thread_id":"one","thread_settings":{"model":"gpt-6.3-astra","reasoning_effort":"persistent"})"));
    log.Line(line("response_item", R"("type":"configuration_update","reasoning":{"effort":"disabled"})"));
    log.Line(usage("main"));
    log.Line(event("item_completed",
        R"("thread_id":"one","turn_id":"t","item":{"type":"SubAgentActivity","kind":"started","model":"gpt-6.3-astra","reasoning_effort":"disabled","agent_thread_id":"child"})"));
    const auto& expected = log.Dispatches.at(L"child").Expected;
    check(expected.Same(persistent) && expected.PersistentAlias && log.Route.Update.PersistentAlias &&
          log.Route.Config().PersistentAlias && log.Effort.empty() && RouteCheck(log.Route, persistent).Verified(),
          "Persistent wire setting on the parent and dispatch");
    log.Line(start);
    check(!log.PreviousIssue, "Persistent transition reported a historical difference");
    TurnRoute turn;
    turn.Context = turn.Applied = persistent;
    turn.Response(A, 1);
    check(RouteCheck(turn, wire).Verified() && turn.Config().Effort.empty(), "no fixed strength in Persistent");
    for (const auto* setting : {L"low", L"medium", L"high", L"xhigh", L"max", L"minimal", L"none"}) {
        ModelChoice option(A, setting);
        check(option.Mode == RunMode::Standard && option.Effort == setting &&
              RouteCheck(turn, option).Status() == L"模式不符", "distinct mode and strength");
    }
    const auto ultra = ModelChoice::ParsePicker(L"GPT-6.3 Astra Ultra");
    turn.Context = turn.Applied = ultra;
    check(turn.Config().Mode == RunMode::Ultra && turn.Config().Effort.empty(), "unknown Ultra strength");
    turn.Update = ModelChoice::FromRequest(L"", L"xhigh");
    check(turn.Config().Effort == L"xhigh" && RouteCheck(turn, ModelChoice::FromRequest(A, L"xhigh")).Verified() &&
          RouteCheck(turn, ModelChoice::FromRequest(A, L"max")).EffortDifference.Known() &&
          RouteCheck(turn, ModelChoice(A, L"xhigh")).Status() == L"模式不符", "independent Ultra strength");

    PickerHistory picker;
    picker.Add({1000, a});
    picker.Add({1400, b});
    picker.Add({1300, a});
    check(picker.Before(L"a", 1320).Same(a) && !picker.Before(L"other", 1000).Known() &&
          !picker.Before(L"other", 4401).Known(), "strict sample time and expiration");
    picker.Reset();
    check(!picker.Before(L"other", 1500).Known() && picker.Before(L"a", 1320).Same(a), "frozen sample after reset");
    picker.Add({2800, b});
    picker.Navigate(true);
    check(picker.Before(L"new", 2900, true).Same(b) && !picker.Before(L"old", 2900).Known(), "draft only");
    picker.Navigate(false);
    check(!picker.Before(L"another", 3000, true).Known(), "navigation isolation");
    for (int i = 1; i <= 257; ++i) {
        picker.Add({4000 + i, a});
        check(picker.Before(std::to_wstring(i), 4001 + i).Same(a), "frozen sample cache insertion");
    }
    picker.Reset();
    check(!picker.Before(L"1", 4002).Known() && picker.Before(L"257", 4258).Same(a), "bounded frozen history");
    View v;
    v.Current = std::make_shared<Log>();
    v.Current->Route.Context = v.Current->Route.Applied = v.Picker = v.Before = normal;
    v.Guard = persistent;
    for (int i = 0; i < 5; ++i) v.Current->Route.Response(A, 101 + i);
    check(v.PreferenceDiffers() && !v.Alert() && v.MainRoute().Verified(), "global preference isolated from active turn");
    v.Picker = v.Before = {};
    check(!v.PreferenceDiffers() && !v.Alert() && v.MainRoute().Verified(), "missing snapshot after restart");
    v.Before = persistent;
    check(v.Alert() && v.MainRoute().Status() == L"模式不符", "actual pre-send mismatch");
    v.Before = {};
    v.Current->Route = {};
    v.Current->Route.Response(A, 123);
    check(!v.Alert() && !v.MainRoute().Verified() && v.MainRoute().Status() == L"缺少预期型号", "response only");
}

void preferences() {
    struct Temp {
        wchar_t path[MAX_PATH]{};
        Temp() { check(GetTempFileNameW(L".", L"rte", 0, path) != 0, "test guard file"); }
        ~Temp() { DeleteFileW(path); }
    } file;
    const std::wstring path = file.path;
    for (const auto& setting : {"persistent"s, "ultra"s, "max"s}) {
        std::ofstream(std::filesystem::path(path), std::ios::binary)
            << "\xEF\xBB\xBFgpt-6.3-astra\r\n" << setting << "\r\n123\r\n";
        RouteGuard guard;
        guard.Load(path);
        check(guard.Choice.Selection() == std::wstring(setting.begin(), setting.end()) && guard.Since == 123,
              "read 2.x guard");
        guard.Save(path, guard.Choice, 456);
        RouteGuard read;
        read.Load(path);
        check(read.Choice.Same(guard.Choice) && read.Since == 456, "guard round trip");
    }
    RouteGuard guard;
    auto ultra = ModelChoice(A, L"ultra").WithFallback(ModelChoice::FromRequest(A, L"xhigh"));
    guard.Save(path, ultra, 750);
    check(guard.Choice.Mode == RunMode::Ultra && guard.Choice.Effort.empty(), "do not pin observed Ultra strength");
    guard.Save(path, ModelChoice::FromRequest(A, L"high"), 789);
    check(guard.Choice.Model == A && guard.Choice.Mode == RunMode::Unknown && guard.Choice.Effort.empty(),
          "cannot pin a request-only strength");
    HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(locked != INVALID_HANDLE_VALUE, "lock guard for rollback test");
    bool failed = false;
    try { guard.Save(path, normal, 1000); } catch (const std::system_error&) { failed = true; }
    CloseHandle(locked);
    RouteGuard old;
    old.Load(path);
    check(failed && old.Since == 789 && guard.Since == 789 && old.Choice.Same(guard.Choice), "failed save preserves guard");
    guard.Save(path, {}, 1200);
    check(!guard.Choice.Known() && !std::filesystem::exists(path), "clear guard");
}

void agents() {
    View v;
    v.Current = std::make_shared<Log>();
    auto& root = *v.Current;
    root.Id = L"root";
    root.Account = L"a";
    root.BeginRoute(L"turn", L"turn", 10);
    root.Route.Context = normal;
    root.Route.Response(A, 20);
    std::vector<Log> logs(128);
    std::vector<const Log*> records;
    for (int i = 0; i < 128; ++i) {
        auto& child = logs[i];
        child.Id = std::to_wstring(i);
        child.ParentId = root.Id;
        child.Account = root.Account;
        child.Child = true;
        const bool different = i == 1, missing = i == 2;
        const auto expected = ModelChoice::FromRequest(different ? A : B, different ? L"max" : L"low");
        root.Activity(root.Id, root.Route.Id, child.Id, L"started", L"/root/agent-" + child.Id, expected, 30);
        if (missing) continue;
        child.At = 40;
        child.Started = 35;
        child.Running = different;
        child.FilePath = L"path-" + child.Id;
        child.BeginRoute(child.Id, root.Route.Id, 35);
        child.Route.Context = {different ? A : B, different ? L"high" : L"low"};
        child.Route.Response(B, 40);
        if (!different) root.Activity(root.Id, root.Route.Id, child.Id, L"completed", L"", {}, 50);
        records.push_back(&child);
    }
    root.Activity(root.Id, root.Route.Id, L"foreign", L"interacted", L"", {}, 60);
    v.CollectAgents(root, records, 100);
    check(v.Agents.size() == 128 && v.MainRoute().Verified() && v.Alert(), "128 dispatches isolated from main turn");
    int verified = 0, differing = 0, pending = 0, running = 0;
    for (const auto& row : v.Agents) {
        check(row.Current && row.Depth == 1, "root turn membership");
        verified += row.Check.Verified();
        differing += row.Check.Alert();
        pending += row.Pending();
        running += row.Running;
        if (row.Pending()) check(row.State == L"已派发" && row.FilePath.empty() && row.Id == L"2", "missing rollout");
        if (row.Check.Verified()) check(row.State == L"已完成" && !row.FilePath.empty(), "completed agent file");
    }
    const auto& first = v.Agents.front();
    check(verified == 126 && differing == 1 && pending == 1 && running == 1 &&
          first.Name() == L"agent-1" && first.Check.ModelDifference.Model == B &&
          first.Check.EffortDifference.Effort == L"high", "dispatch-specific comparison and sorting");
    Log nested, foreign, stale;
    nested.Id = L"nested"; nested.Child = true; nested.ParentId = logs[0].Id;
    nested.Account = root.Account; nested.Route.Root = root.Route.Id; nested.EndState = L"已中断";
    foreign.Id = L"foreign"; foreign.Child = true; foreign.Account = L"b"; foreign.ParentId = root.Id;
    stale.Id = logs[0].Id; stale.Child = true; stale.Archived = true; stale.Account = root.Account;
    stale.At = 3; stale.ParentId = root.Id;
    records.insert(records.end(), {&nested, &foreign, &stale});
    logs[0].Started = 51; logs[0].Running = true; logs[0].At = 60;
    v.CollectAgents(root, records, 100);
    const auto resumed = std::find_if(v.Agents.begin(), v.Agents.end(), [](const AgentRoute& a) { return a.Id == L"0"; });
    check(v.Agents.size() == 129 && resumed != v.Agents.end() && resumed->Resumed && resumed->Running &&
          std::any_of(v.Agents.begin(), v.Agents.end(), [](const AgentRoute& a) {
              return a.Depth == 2 && a.State == L"已中断";
          }), "fork, nested, resumed, archived and account isolation");
    v.CollectAgents(root, records, 1000000);
    check(std::none_of(v.Agents.begin(), v.Agents.end(), [](const AgentRoute& a) { return a.Running; }), "stale activity");
}
} // namespace

int main() {
    try {
        modesAndPicker();
        preferences();
        agents();
        turnEvidence();
        fingerprints();
        std::cout << "PASS | picker, guard, modes, snapshots, reroute, fingerprint attribution, priority and 128 agents\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL | " << error.what() << '\n';
        return 1;
    }
    return 0;
}
