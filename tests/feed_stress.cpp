// End-to-end synthetic regression. Link the unmodified release objects
// feed, desktop, side_route, metrics, routing, week, layout and paint.
#include "../feed.hpp"
#include "../json.hpp"
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#pragma comment(lib, "winsqlite3.lib")

namespace {
namespace fs = std::filesystem;
using namespace pulse;
using std::string;
using std::to_string;
using Clock = std::chrono::steady_clock;

void check(bool ok, const string& why) {
    if (!ok) throw std::runtime_error(why);
}
double ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
void write(const fs::path& path, const string& bytes, bool append = true) {
    std::ofstream stream(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    stream << bytes;
    stream.close();
    check(!!stream, "fixture write failed");
}

struct Sandbox {
    const fs::path base = fs::canonical(fs::temp_directory_path());
    const fs::path root = base / (L"pulse-feed-" + std::to_wstring(GetCurrentProcessId())
                                    + L"-" + std::to_wstring(GetTickCount64()));
    const fs::path home = root / L"合成", local = root / L"local", sessions = home / L"sessions";
    const fs::path nav = local / "Codex" / "Logs" /
        ("codex-desktop-test-" + to_string(GetCurrentProcessId()) + "-t0-test.log");
    const fs::path db = home / ".codex-global-state.sqlite";
    Sandbox() {
        check(fs::create_directory(root), "fresh test directory");
        fs::create_directories(sessions);
        fs::create_directories(nav.parent_path());
        // Process-only overrides, before constructing the real Feed worker.
        for (auto name : {L"USERPROFILE", L"APPDATA", L"TEMP", L"TMP"})
            check(SetEnvironmentVariableW(name, root.c_str()) != FALSE, "private environment");
        check(SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str()) &&
              SetEnvironmentVariableW(L"CODEX_HOME", home.c_str()), "private data roots");
    }
    ~Sandbox() {
        std::error_code ec;
        const auto resolved = fs::canonical(root, ec);
        if (!ec && resolved == root && resolved.parent_path() == base &&
            resolved.filename().wstring().find(L"pulse-feed-") == 0) fs::remove_all(resolved, ec);
        if (ec) std::cerr << "fixture cleanup failed: " << ec.message() << '\n';
    }
    void navigate(const string& page) const {
        write(nav, "info received browser sidebar owner sync ownerRoutePath=" + page + " windowId=1\r\n");
    }
};

bool equal(const Tokens& x, const Tokens& y) {
    return x.Input == y.Input && x.Cached == y.Cached && x.Output == y.Output && x.Reason == y.Reason;
}
string row(const string& kind, const string& fields) {
    return R"({"timestamp":"2024-01-05T09:00:00Z","type":")" + kind + R"(","payload":{)" + fields + "}}\n";
}
struct Chat {
    const int tag;
    const string id;
    const std::wstring wide;
    const fs::path file;
    const int window;
    int n = 0;
    Tokens sum, last;
    Chat(const Sandbox& s, int number, const string& account, const Chat* owner = nullptr)
        : tag(number), id(string(8, char('0' + tag)) + "-0000-1111-2222-333333333333"),
          wide(json::wide(id)), file(s.sessions / ("rollout-" + id + ".jsonl")), window(80000 + tag) {
        string fields = R"("id":")" + id + R"(","thread_source":"user","creator_account_id":")" + account + '"';
        if (owner) fields += R"(,"attached_thread":true,"forked_from_id":")" + owner->id + '"';
        write(file, row("session_meta", fields) +
              row("task_started", R"("turn_id":"t","model_context_window":)" + to_string(window)), false);
        append(tag);
    }
    string next() const {
        const auto k = n + 1;
        return row("token_usage_record",
            R"("thread_id":")" + id + R"(","response_id":")" + id + "-" + to_string(k) +
            R"(","usage":{"input_tokens":)" + to_string(1000*tag + k) +
            R"(,"cached_input_tokens":)" + to_string(k % 137) +
            R"(,"output_tokens":)" + to_string(40*tag + k % 31) +
            R"(,"reasoning_output_tokens":)" + to_string(k % 19) + "}");
    }
    void count() {
        ++n;
        last = {1000*tag + n, n % 137, 40*tag + n % 31, n % 19};
        sum.Input += last.Input;
        sum.Cached += last.Cached;
        sum.Output += last.Output;
        sum.Reason += last.Reason;
    }
    void append(int countRows = 1) {
        string chunk;
        for (int i = 0; i < countRows; ++i) { chunk += next(); count(); }
        write(file, chunk);
    }
    void verify(const SideUsage& result) const {
        check(result.Id == wide && result.Requests == n && equal(result.Sum, sum) &&
              equal(result.Last, last) && result.Context == last.Total() && result.Window == window,
              "side mismatch tab=" + to_string(tag) + " expected=" + to_string(n) +
              " actual=" + to_string(result.Requests));
    }
    void verify(const Log& result) const {
        check(result.Id == wide && result.Samples.size() == size_t(n) && equal(result.Sum, sum) &&
              equal(result.Last, last) && result.Context == last.Total() && result.Window == window,
              "main mismatch tag=" + to_string(tag));
    }
};

struct Database {
    sqlite3* writer = nullptr;
    explicit Database(const fs::path& path) {
        open(path);
        exec("PRAGMA journal_mode=DELETE;"
             "CREATE TABLE settings(scope TEXT, key TEXT, value TEXT, PRIMARY KEY(scope,key)) WITHOUT ROWID");
    }
    ~Database() { if (writer) sqlite3_close(writer); }
    void open(const fs::path& path) {
        check(!writer && sqlite3_open(path.u8string().c_str(), &writer) == SQLITE_OK, "open private SQLite");
        exec("PRAGMA busy_timeout=3000");
    }
    void close() {
        check(sqlite3_close(writer) == SQLITE_OK, "close private SQLite");
        writer = nullptr;
    }
    void exec(const string& sql) {
        if (sqlite3_exec(writer, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error(string("fixture SQL: ") + sqlite3_errmsg(writer));
    }
    void wal() {
        bool ok = false;
        auto confirm = [](void* out, int n, char** fields, char**) {
            *static_cast<bool*>(out) = n == 1 && fields[0] && std::string_view(fields[0]) == "wal";
            return 0;
        };
        check(sqlite3_exec(writer, "PRAGMA journal_mode=WAL", confirm, &ok, nullptr) == SQLITE_OK && ok,
              "WAL not active");
        exec("PRAGMA synchronous=NORMAL");
    }
    void select(const Chat& owner, const Chat& active, const Chat& alternate, const Chat* third = nullptr) {
        auto tab = [&](const Chat& c) {
            return R"({"kind":"local-side-chat","tabId":"sidechat:)" + c.id +
                   R"(","params":{"attached":true,"hostId":"local","conversationId":")" + c.id +
                   R"(","sourceConversationId":")" + owner.id + R"("}})";
        };
        // Keep the tab order fixed across switches. Only activeTabId changes.
        std::vector<const Chat*> tabs{&active, &alternate};
        if (third) tabs.push_back(third);
        std::sort(tabs.begin(), tabs.end(), [](auto x, auto y) { return x->tag < y->tag; });
        string routes, ids;
        for (const auto* t : tabs) {
            if (!ids.empty()) { routes += ','; ids += ','; }
            routes += tab(*t);
            ids += R"("sidechat:)" + t->id + '"';
        }
        // All interpolated strings are locally generated fixture UUIDs.
        const auto value = R"({"version":1,"routes":[)" + routes +
            R"(],"topology":{"layoutMode":"split","rightPanelFullWidth":false,)" +
            R"("right":{"open":true,"tabIds":[)" + ids +
            R"(],"activeTabId":"sidechat:)" + active.id + R"("}}})";
        exec("INSERT OR REPLACE INTO settings VALUES('atom','thread-tab-routes-v1:" + owner.id + "','" + value + "')");
    }
};

struct Window {
    // Never show, activate or attach to an external application.
    HWND handle = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                  nullptr, GetModuleHandleW(nullptr), nullptr);
    Window() { check(handle && !IsWindowVisible(handle), "message-only window"); }
    ~Window() { DestroyWindow(handle); }
};

struct Reader {
    static constexpr UINT notice = WM_APP + 53;
    Window target;
    Feed feed;
    uint64_t polls = 0, epoch = 0;
    std::shared_ptr<View> view;
    std::shared_ptr<ConversationPool> pool;
    std::optional<std::wstring> route;
    bool draft = false;
    std::vector<double> latency;
    Clock::time_point started;

    explicit Reader(const Sandbox& files) : feed(files.home.wstring(), target.handle, notice) {}
    void submit(bool reload = false, bool force = false, bool side = true) {
        started = Clock::now();
        ++polls;
        epoch = side ? 10000 + polls : 0;
        Request q{target.handle, GetCurrentProcessId(), polls, force, reload, draft, route, view, {}, epoch};
        check(feed.request(q), "idle worker refused request");
        ++q.revision;
        check(!feed.request(q), "overwrote an outstanding request");
    }
    void waitForNotice(UINT remove) {
        MSG message{};
        while (!PeekMessageW(&message, target.handle, notice, notice, remove)) {
            check(ms(started) < 15000, "Feed notification timeout");
            check(MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_POSTMESSAGE, MWMO_INPUTAVAILABLE)
                  != WAIT_FAILED, "message wait failed");
        }
        check(message.message == notice && message.hwnd == target.handle, "wrong notification");
    }
    std::unique_ptr<Update> finish() {
        waitForNotice(PM_REMOVE);
        auto u = feed.take();
        check(u && !u->failed && u->host == target.handle && u->pid == GetCurrentProcessId() &&
              u->revision == polls && u->sideEpoch == epoch && !feed.take(), "Feed request identity");
        if (u->view) {
            view = u->view;
            pool = u->pool;
            route = u->route;
            draft = u->draft;
        }
        check(view && view->Desktop && route == u->route && draft == u->draft &&
              pool == u->pool && pool, "missing desktop transition");
        latency.push_back(ms(started));
        return u;
    }
    void main(const Chat& owner, const Chat* pin = nullptr) const {
        check(route == owner.wide && view->Current && view->Manual == bool(pin), "wrong owner or pin");
        (pin ? *pin : owner).verify(*view->Current);
    }
    void poll(const Chat& owner, const Chat* side, bool reload = false, const Chat* pin = nullptr) {
        submit(reload);
        auto u = finish();
        main(owner, pin);
        check(!u->settings && !draft && bool(u->side) == bool(side),
              "side presence mismatch at poll " + to_string(polls));
        if (side) side->verify(*u->side);
    }
    void report() {
        std::sort(latency.begin(), latency.end());
        std::cout << "polls=" << polls << " busy_rejections=" << polls
                  << " p50_ms=" << latency[latency.size()/2] << " p95_ms=" << latency[latency.size()*95/100]
                  << " max_ms=" << latency.back() << '\n';
    }
};

struct Lock {
    HANDLE handle;
    explicit Lock(const fs::path& path) : handle(CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr,
                                                           OPEN_EXISTING, 0, nullptr)) {
        check(handle != INVALID_HANDLE_VALUE, "lock private fixture");
    }
    ~Lock() { CloseHandle(handle); }
};

void test() {
    auto start = Clock::now();
    Sandbox files;
    Chat a(files, 1, "shared"), b(files, 2, "shared", &a), c(files, 3, "other", &a);
    Chat d(files, 4, "shared"), e(files, 5, "another", &d), sentinel(files, 6, "pending", &a);
    Chat third(files, 7, "third", &a);
    Database db(files.db);
    db.select(a, b, c);
    db.select(d, e, b);
    files.navigate("/local/" + a.id);
    Reader r(files);
    r.poll(a, &b);
    std::cout << "WinSQLite " << sqlite3_libversion() << " | private Feed worker ready\n";
    auto account = [&] {
        const auto& all = r.view->Account[UsageAll];
        check(all.Requests == a.n + b.n + d.n &&
              all.Sum.Total() == a.sum.Total() + b.sum.Total() + d.sum.Total(), "account failed to catch up");
    };
    account();

    // A changed index title is observable *only* after a full Catalog scan.
    // This identifies probes within a scan interval without guessing how
    // long it took the worker or filesystem to service any one operation.
    int fast = 0, split = 0;
    const auto live = Clock::now();
    for (int batch = 0; batch < 3 && !fast; ++batch) {
        r.poll(a, &b, true);
        const auto title = "checkpoint-" + to_string(batch);
        write(files.home / "session_index.jsonl",
              R"({"id":")" + a.id + R"(","thread_name":")" + title + "\"}\n");
        std::ofstream writer(b.file, std::ios::binary | std::ios::app);
        for (int i = 0; i < 32; ++i) {
            const string item = b.next();
            writer << item.substr(0, item.size()-1) << std::flush;
            check(!!writer, "partial write");
            r.poll(a, &b);
            writer << '\n' << item << std::flush; // replay must not double count
            check(!!writer, "complete write");
            b.count();
            r.poll(a, &b);
            ++split;
            if (r.view->Current->Title != json::wide(title)) ++fast;
        }
        writer.close();
        check(!!writer, "close live writer");
        const auto previous = a;
        auto held = r.view;
        a.append(3);
        b.append(2);
        const auto deadline = Clock::now() + std::chrono::seconds(15);
        while (r.view->Current->Title != json::wide(title) ||
               r.view->Account[UsageAll].Requests != a.n + b.n + d.n) {
            check(Clock::now() < deadline, "periodic full scan did not publish the new account total");
            Sleep(20);
            r.submit();
            auto u = r.finish();
            check(u->side && r.view->Current, "lost one half during parallel appends");
            b.verify(*u->side);
            // Main dashboard counters may be batched until the full scan.
            r.main(r.view->Current->Samples.size() == size_t(previous.n) ? previous : a);
        }
        previous.verify(*held->Current);
        r.main(a);
        account();
    }
    check(fast > 0, "no confirmed incremental updates exercised");
    std::cout << "split_writes=" << split << " replays=" << split << " confirmed_between_scans=" << fast
              << " account_caught_up=1 live_ms=" << ms(live) << '\n';

    // The dashboard pin is a UI choice. The side panel always belongs to
    // the actual desktop owner, even when showing a different main chat.
    files.navigate("/local/" + d.id);
    r.poll(d, &e);
    files.navigate("/local/" + a.id);
    r.poll(a, &b);
    r.pool->Pin(a.wide, d.wide);
    r.submit(false, true);
    auto pinned = r.finish();
    r.main(a, &d);
    check(bool(pinned->side), "pin lost side");
    b.verify(*pinned->side);
    db.select(a, c, b);
    c.append();
    r.poll(a, &c, false, &d);
    r.pool->Pin(a.wide, L"");
    r.submit(false, true, false);
    auto hidden = r.finish();
    r.main(a);
    check(!hidden->side && !hidden->sideEpoch, "disabled side panel still has data");
    db.select(a, e, c); // Valid layout UUID, wrong fork in the actual rollout.
    r.poll(a, nullptr);
    db.select(a, c, b);
    r.poll(a, &c);
    for (bool settings : {true, false}) {
        files.navigate(settings ? "/settings/general" : "/local/client-new-thread:test");
        r.submit();
        auto off = r.finish();
        check(off->settings == settings && off->draft != settings && !off->side &&
              off->route == L"" && !r.view->Current, "settings or draft leaked a reading");
        files.navigate("/local/" + a.id);
        r.poll(a, &c);
    }
    std::cout << "pin=1 owner_fork_rejected=1 hidden=1 settings=1 draft=1\n";

    db.exec("BEGIN EXCLUSIVE");
    db.select(a, b, c);
    for (int i = 0; i < 8; ++i) r.poll(a, nullptr);
    db.exec("ROLLBACK");
    r.poll(a, &c);
    db.close();
    const auto absent = files.root / "temporarily-hidden.sqlite";
    fs::rename(files.db, absent);
    r.poll(a, nullptr);
    r.poll(a, nullptr, true);
    check(!fs::exists(files.db), "reader created a missing SQLite file");
    fs::rename(absent, files.db);
    r.poll(a, &c);
    db.open(files.db);
    {
        Lock blocked(c.file);
        for (int i = 0; i < 8; ++i) r.poll(a, nullptr);
    }
    c.append();
    r.poll(a, &c);
    {
        Lock blocked(files.nav);
        r.submit();
        auto off = r.finish();
        check(!off->side && off->route == L"" && !r.view->Current, "locked desktop retained a chat");
    }
    r.poll(a, &c);
    const auto moved = files.root / "temporarily-hidden";
    fs::rename(c.file, moved);
    r.poll(a, nullptr);
    r.poll(a, nullptr, true); // guarantee eviction from the catalog
    fs::rename(moved, c.file);
    const auto restore = Clock::now();
    unsigned probes = 0;
    for (;;) {
        ++probes;
        r.submit();
        auto u = r.finish();
        r.main(a);
        if (u->side) { c.verify(*u->side); break; }
        check(ms(restore) < 15000, "restored rollout not rediscovered");
        Sleep(25);
    }
    std::cout << "db_locked=8 db_missing=2 file_locked=8 desktop_locked=1 recovery_polls=" << probes
              << " recovery_ms=" << ms(restore) << '\n';

    db.wal();
    // Keep three side tabs open, including a previously idle one.
    Chat* tabs[] = {&b, &c, &third};
    for (int i = 0; i < 96; ++i) {
        auto& active = *tabs[i % 3];
        auto& inactive = *tabs[(i + 1) % 3];
        inactive.append(2);
        active.append();
        db.select(a, active, inactive, tabs[(i + 2) % 3]);
        r.poll(a, &active);
    }
    std::cout << "three_open_tabs=96 third_selected=32 requests_third=" << third.n << '\n';
    db.select(a, sentinel, c);
    r.poll(a, &sentinel); // The uncommitted sentinel would otherwise be valid.
    db.select(a, c, b);
    r.poll(a, &c);
    const auto concurrent = Clock::now();
    constexpr int rounds = 256;
    int before = 0, after = 0, unavailable = 0;
    for (int i = 0; i < rounds; ++i) {
        auto& old = i % 2 ? b : c;
        auto& next = i % 2 ? c : b;
        old.append(2);
        next.append(4);
        db.exec("BEGIN IMMEDIATE");
        db.select(a, sentinel, old);
        r.poll(a, &old); // no commit yet: only the old tab is allowed
        db.select(a, next, old);
        r.submit(i % 32 == 0);
        // Force a known old snapshot for 1/4 of the requests by keeping
        // the posted notification queued. The rest race the COMMIT freely.
        const bool posted = i % 4 == 1;
        if (posted) r.waitForNotice(PM_NOREMOVE);
        db.exec("COMMIT");
        auto u = r.finish();
        r.main(a);
        if (posted) check(u->side && u->side->Id == old.wide, "queued snapshot changed across commit");
        // Request-to-take overlaps COMMIT. Old and new are both valid,
        // absence is safe during contention, any other ID is a leak.
        if (!u->side) ++unavailable;
        else if (u->side->Id == old.wide) { old.verify(*u->side); ++before; }
        else { next.verify(*u->side); ++after; }
        r.poll(a, &next); // first stable post-commit poll must converge
    }
    check(before + after > rounds/4, "all racing boundary reads unavailable");
    std::cout << "WAL switches=" << rounds << " isolated=" << rounds << " boundary_old=" << before
              << " boundary_new=" << after << " boundary_empty=" << unavailable
              << " queued_before=" << rounds/4 << " stable_after=" << rounds
              << " wrong=0 ms=" << ms(concurrent) << '\n';

    // Change desktop owner while a request is outstanding. Whichever
    // navigation was observed, both halves must belong to that same owner.
    int earlier = 0, later = 0;
    for (int i = 0; i < 64; ++i) {
        const auto& old = i % 2 ? d : a;
        const auto& next = i % 2 ? a : d;
        const auto& oldSide = i % 2 ? e : c;
        const auto& nextSide = i % 2 ? c : e;
        r.submit(i % 8 == 0);
        files.navigate("/local/" + next.id);
        auto u = r.finish();
        check(bool(u->side), "owner transition lost side");
        if (r.route == old.wide) { r.main(old); oldSide.verify(*u->side); ++earlier; }
        else { r.main(next); nextSide.verify(*u->side); ++later; }
        r.poll(next, &nextSide);
    }
    r.poll(a, &c, true);
    account();
    std::cout << "owners=64 previous=" << earlier << " next=" << later << " mixed=0"
              << " requests_b=" << b.n << " requests_c=" << c.n << '\n';
    r.report();
    std::cout << "PASS | synthetic Feed end-to-end total_ms=" << ms(start) << '\n';
}
} // namespace

int main() {
    try {
        test();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL | " << e.what() << '\n';
        return 1;
    }
}
