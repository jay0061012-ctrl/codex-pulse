#include "../metrics.hpp"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace pulse;
using std::string;
namespace fs = std::filesystem;

void check(bool passed, const char* reason) {
    if (!passed) throw std::runtime_error(reason);
}

struct TestFiles {
    fs::path home = fs::temp_directory_path() / (L"pulse-metrics-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    fs::path folder = home / L"sessions" / L"year";
    fs::path a = folder / L"rollout-a.jsonl", b = folder / L"rollout-b.jsonl";
    fs::path c = folder / L"rollout-child.jsonl", index = home / L"session_index.jsonl";
    fs::path previous = home / L"archived_sessions" / L"rollout-old.jsonl";
    TestFiles() {
        check(fs::create_directory(home), "fixture directory");
        fs::create_directories(folder);
        fs::create_directory(previous.parent_path());
    }
    ~TestFiles() {
        std::error_code ec;
        for (const auto& path : {a,b,c,index,previous,folder,folder.parent_path(),previous.parent_path(),home})
            fs::remove(path, ec);
    }
};

void write(const fs::path& path, const string& data, bool append = false) {
    std::ofstream out(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    out << data;
    check(!!out, "write fixture");
}

string iso(int64_t ms) {
    ULARGE_INTEGER ticks{};
    ticks.QuadPart = static_cast<ULONGLONG>(ms + 11644473600000LL) * 10000;
    FILETIME ft{ticks.LowPart,ticks.HighPart};
    SYSTEMTIME t{};
    check(FileTimeToSystemTime(&ft, &t) != 0, "fixture date");
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                  t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return buf;
}

const int64_t day = LocalMidnight(20261213) * 1000;
const int64_t noon = day + 12 * 3600000;

string line(const string& kind, const string& fields, int64_t ms = noon) {
    return R"({"timestamp":")" + iso(ms) + R"(","type":")" + kind + R"(","payload":{)" + fields + "}}\n";
}
string msg(const string& type, const string& fields, int sec) {
    return line("event_msg", R"("type":")" + type + "\"," + fields, noon + sec * 1000);
}
string meta(const string& id, const string& source = "user", const string& account = "a") {
    return line("session_meta", R"("id":")" + id + R"(","creator_account_id":")" + account +
                R"(","thread_source":")" + source + "\"");
}
string record(const string& id, int64_t ms, const string& extra = "") {
    return line("token_usage_record", R"("response_id":")" + id + "\"," + extra +
                R"("model":"gpt-test","usage":{"input_tokens":100,"cached_input_tokens":80,"output_tokens":20,"reasoning_output_tokens":9})", ms);
}
const auto start = msg("task_started", R"("turn_id":"t","root_turn_id":"t","model_context_window":1000)", 1);
const auto quota = msg("token_count", R"("info":{"model_context_window":1000,"total_token_usage":{"total_tokens":120},"last_token_usage":{"input_tokens":100,"cached_input_tokens":80,"output_tokens":20}},"rate_limits":{"limit_id":"codex","primary":{"used_percent":20.5,"window_minutes":300},"secondary":{"used_percent":80,"window_minutes":10080}})", 5);

void parsing() {
    Log log;
    log.Line(LR"({"timestamp":"2026-12-13T12:00:00.012345+08:00","type":"event_msg","payload":{"type":"task_started","turn_id":"one"}})");
    check(log.Started == 1797134400012LL, "ISO offset and fractional seconds");
    log.Line(record("clamped",noon,R"("extra":{"model":"ignored","usage":{}},)"));
    check(log.Model == L"gpt-test" && log.Last.Reason == 9, "typed data only");
    log.Line(msg("item_completed", R"("item":{"type":"McpToolCall"})", 1));
    log.Line(msg("item_completed", R"("item":{"type":"CommandExecution"})", 2));
    log.Line(msg("item_completed", R"("item":{"type":"FileChange"})", 3));
    log.Line(msg("item_completed", R"("item":{"type":"ImageView"})", 4));
    log.Line(msg("item_completed", R"("item":{"type":"UserMessage"})", 5));
    log.Line(msg("item_completed", R"("item":{"type":"AgentMessage"})", 6));
    check(log.Commands==2 && log.Mcp==1 && log.Other==1 && log.Steps()==6, "tools and steps");
    log.Line(line("compacted", R"("message":"done")"));
    auto snapshot = log.Snapshot();
    log.Line(line("response_item", R"("type":"compaction")"));
    log.Line(msg("item_completed", R"("item":{"type":"ContextCompaction"})", 7));
    log.Line(line("compacted", R"("message":"again")"));
    check(log.Compressions == 2 && snapshot->Compressions == 1 && !log.Context, "completed compactions");
    log.Line(line("token_usage_record", R"("response_id":"other","usage":{"input_tokens":20,"cached_input_tokens":90,"output_tokens":8,"reasoning_output_tokens":28})"));
    check(log.Last.Hit() == 100 && log.Last.Uncached() == 0 && log.Last.Reason == 8, "clamped counters");
    Log old;
    old.Line(quota);
    old.Line(quota);
    old.Line(record("preferred", noon+7000));
    check(old.Samples.size()==1 && old.Samples.front().Id==L"preferred" && old.Sum.Total()==120,
          "prefer explicit responses over legacy counts");
    old.Line(msg("token_count", R"("rate_limits":{"primary":{"used_percent":99,"window_minutes":300}})", 2));
    check(old.Quota && old.Quota->At == noon + 5000 && old.Quota->Values.size() == 2,
          "an out-of-order quota snapshot cannot replace a newer one");
    Log many;
    for (int i=0;i<2048;++i) many.Line(record(std::to_string(i),noon+i));
    for (int i=2047;i>=0;--i) many.Line(record(std::to_string(i),noon+3000+i));
    check(many.Samples.size()==2048 && many.Route.Responses==2048 && many.Sum.Total()==2048*120,
          "response IDs survive collisions, growth and reverse replay");
    const string uuid = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
    const string suffix(50, 'a');
    const std::vector<string> keys{
        uuid, "A" + uuid.substr(1), uuid.substr(0,35) + "f", "aaaaaaaa_bbbb-cccc-dddd-eeeeeeeeeeee",
        "resp_" + suffix, "RESP_" + suffix, "resp_" + suffix.substr(0,49) + "b",
        "resp_" + suffix.substr(0,49) + "A", "resp_" + suffix + "a", "中文123" + suffix,
        "resp_" + string(50,'0'), "00000000-0000-0000-0000-000000000000"
    };
    Log keyed;
    for (const auto& id : keys) {
        keyed.Line(record(id,noon));
        keyed.Line(record(id,noon+1000));
    }
    check(keyed.Samples.size()==keys.size() && keyed.Sum.Total()==1440,
          "packed and verbatim IDs retain case, separators, prefix, length and all digits");
}

void catalog() {
    TestFiles f;
    const auto reason = msg("item_completed", R"("item":{"type":"Reasoning","text":")" +
        string(330000, 'x') + R"("},"started_at_ms":)" + std::to_string(noon + 2000), 3);
    auto first = record("a1",noon+4000), partial = record("a2",noon+8000);
    partial.pop_back();
    write(f.a, meta("one") + start + reason + first + quota + quota + first + partial);
    write(f.b, meta("other","user","b") + record("b1",noon+2000));
    write(f.c, meta("child","subagent") + meta("parent","user","b") + first + record("a3",noon+10000));
    write(f.index, R"({"id":"one","thread_name":" \u5206\u6790\n对话 \"A\"  "})");
    Catalog db(f.home.wstring());
    check(db.Refresh(), "initial scan");
    auto v = db.Read(L"",noon);
    check(v.Files == 3 && v.Current && v.Current->Id == L"one" && v.Choices.size()==1, "visible account");
    check(v.Current->Label()==L"分析 对话 \"A\"" && v.Choices[0].Label()==v.Current->Label(), "escaped session title");
    check(v.Current->Sum.Total()==120 && v.Current->Sum.Hit()==80 && v.Current->Samples.front().Speed()==10,
          "dedup and long message timing");
    check(v.Month.Total()==120 && v.Days.size()==1 && v.Account[UsageToday].Sum.Total()==240, "account and chat scope");
    check(v.Quota && v.Quota->Values.size()==2 && v.Quota->Values[0].Remaining==79.5, "fractional limits");
    check(!db.Refresh(), "partial line not committed");
    write(f.a,"\n"+msg("task_complete",R"("duration_ms":9000,"time_to_first_token_ms":300)",11),true);
    check(db.Refresh(), "completed line");
    auto next = db.Read(L"one", noon);
    check(next.Manual && next.Current->Sum.Total()==240 && next.Account[UsageToday].Sum.Total()==360 &&
          next.Current->FinishedOutput==40 && next.Current->Ttft==std::vector<int64_t>{300}, "incremental update");
    check(v.Current->Sum.Total()==120 && !db.Read(L"",LocalMidnight(20270101)*1000).Month.Total(), "snapshot and month");
    {
        std::ofstream writer(f.a, std::ios::binary | std::ios::app);
        writer << partial.substr(0,3) << std::flush;
        check(!db.Refresh(L"one"), "live partial record");
        writer << record("a3",noon + 12000).substr(3) << std::flush;
        check(db.Refresh(L"one") && db.Read(L"", noon).Current->Sum.Total()==360, "live writer");
    }
    write(f.c,"");
    check(db.Refresh() && db.Read(L"", noon).Account[UsageMonth].Sum.Total()==360, "truncation");
    const auto month = LocalMidnight(20261201)*1000;
    write(f.c,meta("child","subagent")+record("prior",month-1)+record("first",month)+
          record("last",day-1)+record("today",day)+record("future",LocalMidnight(20261214)*1000));
    check(db.Refresh(), "updated child");
    v = db.Read(L"",noon);
    check(v.Account[UsageToday].Sum.Total()==480 && v.Account[UsageMonth].Sum.Total()==720, "local date boundaries");
    fs::remove(f.c);
    check(db.Refresh() && db.Read(L"",noon).Account[UsageMonth].Sum.Total()==360, "removed child");
    write(f.a,meta("one")+quota+quota);
    db.Refresh();
    v = db.Read(L"",noon);
    check(v.Current->Sum.Total()==120 && v.Current->Window==1000, "legacy dedup after truncation");
    write(f.c,meta("new","agent_created_thread")+record("new",noon+20000));
    write(f.previous,meta("archived")+record("old",noon+30000));
    db.Refresh();
    std::vector<std::wstring> visited{L"one",L"new",L"archived"};
    v = db.Read(L"",noon,L"new",&visited);
    check(v.Current->Id==L"new" && v.Choices.size()==2 && v.Choices.front().Id==L"new", "visit order");
    check(db.Read(L"",noon,L"archived",&visited).Current->Archived &&
          !db.Read(L"one",noon,L"missing",&visited).Current, "archived and unresolved conversations");
    check(db.Read(L"one",noon,L"new",&visited).Manual && !db.Read(L"other",noon,L"new",&visited).Manual,
          "manual session boundaries");
}

void workspaces() {
    TestFiles f;
    const auto month = LocalMidnight(20261201) * 1000;
    auto root = line("session_meta", R"("id":"root","creator_account_id":"a","cwd":"\\\\?\\D:\\App\\Project\\")");
    auto other = line("session_meta", R"("id":"other","creator_account_id":"a","cwd":"E:/App/Project")");
    auto agent = line("session_meta", R"("id":"agent","creator_account_id":"a","thread_source":"subagent","parent_thread_id":"root","cwd":"D:/scratch")");
    auto nested = line("session_meta", R"("id":"nested","creator_account_id":"a","thread_source":"subagent","parent_thread_id":"agent","cwd":"D:/tmp")");
    write(f.a, root + record("x", noon) + record("old", month - 1));
    write(f.b, other + record("y", day - 1) + record("z", month));
    write(f.c, agent + record("x", noon) + record("a", noon));
    write(f.previous, nested + record("b", day) + record("tomorrow", LocalMidnight(20261214)*1000));
    Catalog db(f.home.wstring());
    check(db.Refresh(), "workspace scan");
    auto v = db.Read(L"",noon,L"root");
    check(v.Current && v.Current->Directory == L"D:\\App\\Project" && v.Workspaces.size() == 2,
          "extended path, same basename and nested agents attributed to parent");
    auto rows = v.RankedWorkspaces(UsageMonth);
    check(rows.size()==2 && rows[0]->Current && rows[0]->Usage[UsageMonth].Requests==3 &&
          rows[0]->Usage[UsageToday].Sum.Total()==360 && rows[1]->Usage[UsageMonth].Sum.Total()==240 &&
          v.Account[UsageToday].Sum.Total()==360 && v.Account[UsageMonth].Sum.Total()==600 &&
          v.Account[UsageAll].Sum.Total()==720 && v.Account[UsageAll].Requests==6 &&
          v.Account[UsageAll].Sum.Cached==480 && v.RankedWorkspaces(UsageToday).size()==1,
          "daily, monthly and all-time totals include archives, deduplicate copies and exclude tomorrow");
    auto pin = db.Read(L"other",noon,L"root");
    check(pin.Manual && pin.RankedWorkspaces(UsageMonth)[1]->Current &&
          !pin.RankedWorkspaces(UsageToday)[0]->Current,"pinned scope with no usage today");
    fs::remove(f.b); fs::remove(f.previous); db.Refresh();
    write(f.b,line("session_meta",R"("id":"cli","creator_account_id":"a","source":"cli","cwd":"d:/app/./project/")")+
          record("y", noon)+record("z", noon));
    write(f.previous, meta("unknown") + record("u",noon));
    db.Refresh(); v = db.Read(L"",noon,L"root"); rows = v.RankedWorkspaces(UsageToday);
    check(rows.size()==2 && rows[0]->Current && rows[0]->Usage[UsageToday].Requests==4 &&
          rows[1]->Path.empty() && v.Account[UsageToday].Requests==5,
          "case and slash aliases, CLI and unknown directory bucket");
    fs::remove(f.b); fs::remove(f.previous); db.Refresh();
    write(f.b,meta("foreign","user","b")+record("y",noon)+record("z",noon));
    write(f.previous, meta("unknown")+line("turn_context", R"("cwd":"D:/App/Projects")") + record("u",noon));
    db.Refresh(); v = db.Read(L"",noon,L"root"); rows = v.RankedWorkspaces(UsageToday);
    check(rows.size()==2 && rows[1]->Path==L"D:\\App\\Projects" && v.Account[UsageToday].Requests==3,
          "context directory fallback, separate sibling folders and account isolation");
    Log network, drive, posix;
    network.Line(line("session_meta", R"("id":"unc","cwd":"\\\\?\\UNC\\server\\share\\dir\\")"));
    drive.Line(line("session_meta", R"("id":"drive","cwd":"D:/")"));
    posix.Line(line("session_meta", R"("id":"linux","cwd":"/work/Project/")"));
    check(network.Directory==L"\\\\server\\share\\dir" && drive.Directory==L"D:\\" &&
          posix.Directory==L"/work/Project", "UNC, drive root and POSIX directory");
}

void workspaceCopies() {
    TestFiles f;
    write(f.a,line("session_meta",R"("id":"same","creator_account_id":"a","cwd":"D:/active")")+
          record("shared",noon));
    write(f.previous,line("session_meta",R"("id":"same","creator_account_id":"a","cwd":"D:/old")")+
          record("shared",noon)+record("archive-only",noon));
    Catalog db(f.home.wstring());
    db.Refresh(); auto v=db.Read(L"",noon,L"same");
    check(v.Workspaces.size()==1 && v.Workspaces[0].Current && v.Workspaces[0].Path==L"D:\\active" &&
          v.Workspaces[0].Usage[UsageAll].Requests==2,"archive and live copies use one preferred thread directory");
    write(f.b,line("session_meta",R"("id":"solo","cwd":"D:/only")")+record("one",noon));
    write(f.c,line("session_meta",R"("id":"unspecified","cwd":"D:/other")")+record("two",noon));
    db.Refresh(); v=db.Read(L"",noon,L"solo");
    check(v.Current && !v.Current->KnownAccount() && v.Choices.size()==1 && v.Workspaces.size()==1 &&
          v.Account[UsageAll].Requests==1,"unknown account never merges with unrelated sessions");
}

void route() {
    TestFiles f;
    auto usage = [](const string& id, const string& fp) {
        return record(id+fp,noon+4000,R"("thread_id":")"+id+R"(","turn_id":"t","system_fingerprint":")"+fp+"\",");
    };
    write(f.a,meta("main")+start+usage("main","fp_A"));
    write(f.c,line("session_meta",R"("id":"sub","creator_account_id":"a","thread_source":"subagent","parent_thread_id":"main","subagent_history_start_ordinal":4)")+
              "\n"+meta("copied")+usage("sub","copied")+start+usage("sub","fp_X"));
    Catalog db(f.home.wstring());
    db.Refresh(L"main");
    auto read = [&](){return db.Read(L"",noon+8000,L"main");};
    auto first = read();
    check(!first.FingerprintChanged() && first.Agents.size()==1 && first.Agents[0].Running &&
          first.Account[UsageToday].Sum.Total()==240, "initial routes and physical copy boundary");
    auto partial = usage("sub","fp_Y"); partial.pop_back();
    write(f.c,partial,true);
    check(!db.RefreshRoute(first,L"main"), "defer incomplete record");
    write(f.c,"\n",true);
    check(!db.RefreshRoute(first,L"other") && !db.RefreshRoute(db.Read(L"main",noon,L"main"),L"main"),
          "only the visible unpinned route");
    check(db.RefreshRoute(first,L"main") && !first.FingerprintChanged(), "child evidence before scan");
    auto next = read();
    check(next.FingerprintChanged() && !next.Alert() && next.Agents[0].Check.Turn.Change->From==L"fp_X",
          "child fingerprint transition");
    write(f.a,usage("main","fp_B"),true);
    check(db.RefreshRoute(next,L"main") && read().Current->Route.Change->From==L"fp_A", "main fingerprint");
    write(f.a,line("model_rerouted",R"("turn_id":"t","thread_id":"main","from_model":"gpt-test","to_model":"gpt-next")",noon+6000),true);
    check(db.RefreshRoute(next,L"main") && read().Current->Route.RedirectAt==noon+6000, "direct reroute");
    check(db.Refresh(L"main") && !db.Refresh(L"main"), "one pending refresh");
    write(f.a,msg("task_complete",R"("turn_id":"t","duration_ms":4500)",7),true);
    check(!db.RefreshRoute(next,L"main") && db.Refresh(L"main") && !read().Current->Running &&
          read().Current->Sum.Total()==240, "resumed ordinary refresh");
    for (int i = 0; i < 100; ++i) check(!db.RefreshRoute(next,L"main"), "idle fast check");
}
} // namespace

int main() {
    try {
        parsing(); catalog(); workspaces(); workspaceCopies(); route();
        std::cout << "PASS | catalog, limits, long and partial lines, live writer, dedup, accounts, calendar, "
                     "workspace ranking, archives, nested agents, navigation, foreground route updates and 100 idle probes\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL | " << e.what() << '\n';
        return 1;
    }
}
