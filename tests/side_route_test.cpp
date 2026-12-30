#include "../side_route.hpp"
#include "../json.hpp"
#include <winsqlite/winsqlite3.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <iostream>
#include <stdexcept>
#include <vector>

#pragma comment(lib, "winsqlite3.lib")

namespace {
namespace fs = std::filesystem;
using pulse::ActiveSideRoute;
using pulse::json::wide;
using std::string;

const string owner = "11111111-0000-1111-2222-333333333333";
const string first = "22222222-0000-1111-2222-333333333333";
const string second = "bbbbbbbb-0000-1111-2222-333333333333";

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

string route(const string& id) {
    return R"({"kind":"local-side-chat","params":{"attached":true,"conversationId":")" + id +
           R"(","sourceConversationId":")" + owner +
           R"(","hostId":"local","title":"{\"tabId\":\"sidechat:fake\"}"},"tabId":"sidechat:)" + id + R"("})";
}

string state(const string& routes, const string& active) {
    return R"({"routes":[)" + routes +
           R"(],"topology":{"focusArea":"main","layoutMode":"split","right":{"activeTabId":"sidechat:)" +
           active + R"(","open":true,"tabIds":["sidechat:)" + first + R"(","sidechat:)" + second +
           R"("]},"rightPanelFullWidth":false},"version":1})";
}

string replace(string text, const string& old, const string& next) {
    const auto pos = text.find(old);
    require(pos != string::npos, "missing fixture field");
    return text.replace(pos, old.size(), next);
}

// Only the synthetic database in this freshly created directory is writable.
struct Fixture {
    fs::path root = fs::temp_directory_path() / (L"Pulse 侧栏-" + std::to_wstring(GetCurrentProcessId())
                    + L"-" + std::to_wstring(GetTickCount64()));
    fs::path path = root / L".codex-global-state.sqlite";
    sqlite3* db = nullptr;
    Fixture() { require(fs::create_directory(root), "fresh test directory"); }
    ~Fixture() {
        if (db) sqlite3_close(db);
        std::error_code ec;
        fs::remove(path, ec);
        fs::remove(root, ec);
    }
    void exec(const string& sql) {
        require(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK, "fixture SQL");
    }
    void init() {
        require(sqlite3_open(path.u8string().c_str(), &db) == SQLITE_OK, "create test database");
        exec("CREATE TABLE settings(scope TEXT, key TEXT, value TEXT, PRIMARY KEY(scope,key)) WITHOUT ROWID");
    }
    void set(const string& value, const string& scope = "atom", const string& parent = owner) {
        sqlite3_stmt* stmt = nullptr;
        require(sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO settings VALUES(?1,?2,?3)", -1,
                                   &stmt, nullptr) == SQLITE_OK, "prepare fixture");
        const auto key = "thread-tab-routes-v1:" + parent;
        sqlite3_bind_text(stmt, 1, scope.c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 3, value.data(), static_cast<int>(value.size()), SQLITE_STATIC);
        const auto rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        require(rc == SQLITE_DONE, "write fixture");
    }
    std::wstring read(const string& parent = owner) const {
        return ActiveSideRoute(root.wstring(), wide(parent));
    }
};

void test() {
    Fixture f;
    const auto a = route(first), b = route(second), both = a + "," + b;
    const auto valid = state(both, second);
    require(f.read().empty() && !fs::exists(f.path), "missing file was created");
    f.init();
    f.set(valid, "global");
    require(f.read().empty(), "wrong scope");
    f.set(valid);
    require(f.read() == wide(second), "active tab is second, main retains focus");
    require(ActiveSideRoute(f.root.wstring(), wide(first)).empty(), "wrong owner");
    require(ActiveSideRoute(f.root.wstring(), L"").empty(), "draft");
    f.set(state(both, first));
    require(f.read() == wide(first), "active route did not follow tab switch");

    auto reject = [&](const string& data, const char* reason) {
        f.set(data);
        require(f.read().empty(), reason);
    };
    reject(state(a, second), "unselected route");
    reject(state(b + "," + b, second), "duplicate active route");
    reject(replace(state(route(owner), owner), R"("sidechat:)" + second + R"("])",
                   R"("sidechat:)" + owner + R"("])"), "owner cannot be its own side chat");
    const string badId = "zzzzzzzz-0000-1111-2222-333333333333";
    reject(replace(state(route(badId), badId), R"("sidechat:)" + second + R"("])",
                   R"("sidechat:)" + badId + R"("])"), "malformed thread ID");
    reject(state(replace(b, owner, first), second), "source mismatch");
    reject(state(replace(b, second, first), second), "conversation ID mismatch");
    reject(replace(valid, R"("open":true)", R"("open":false)"), "closed");
    reject(replace(valid, "split", "single"), "layout");
    reject(replace(valid, "false", "true"), "full width");
    reject(replace(valid, R"("tabIds":[)", R"("removed":[)"), "missing tab list");
    reject(replace(valid, R"("sidechat:)" + second + R"("])", R"("deleted"])"), "removed tab");
    reject(state(replace(b, "local-side-chat", "text-file-editor"), second), "non-chat");
    reject(state(replace(b, R"("local")", R"("remote")"), second), "wrong host");
    reject(state(replace(b, "true", R"("true")"), second), "quoted boolean");
    reject(state(replace(b, "true", "false"), second), "not attached");
    reject(state(R"({"nested":)" + b + "}", second), "nested fake fields");
    for (const char* field : {"version", "routes", "topology", "layoutMode", "right", "rightPanelFullWidth",
                              "open", "activeTabId", "tabIds", "kind", "tabId", "params", "attached",
                              "hostId", "sourceConversationId", "conversationId"}) {
        reject(replace(state(b, second), string("\"") + field + "\":", R"("removed":)"), field);
    }
    reject(valid + "!", "invalid JSON");
    reject(valid + '\0' + "garbage", "embedded NUL");
    reject(replace(valid, "fake", "\xc0\xaf"), "invalid UTF-8");
    reject(replace(valid, R"("version":1)", R"("version":2)"), "unknown version");
    reject(replace(valid, R"("version":1)", R"("version":true)"), "boolean version");
    reject(replace(valid, R"("open":true)", R"("open":true,"activeTabId":"sidechat:)" + first + '"'),
           "two distinct active IDs");
    reject(replace(valid, R"("open":true)", R"("open":true,"activeT\u0061bId":"sidechat:)" + first + '"'),
           "escaped duplicate active ID");
    reject(replace(valid, R"("rightPanelFullWidth")", R"("right":{"open":false},"rightPanelFullWidth")"),
           "duplicate right panel");
    reject(replace(valid, R"("sidechat:)" + first + R"(","sidechat:)",
                   R"("sidechat:)" + second + R"(","sidechat:)"), "duplicate open tab");
    reject(state(replace(b, R"("hostId")", R"("conversationId":")" + first + R"(","hostId")"), second),
           "duplicate conversation ID");
    reject(state(replace(b, R"(},"tabId")", R"(},"params":{},"tabId")"), second), "duplicate params");
    f.set(replace(replace(valid, "fake", "中文 🐾"), R"("version":1)", R"("version":1.0)"));
    require(f.read() == wide(second), "UTF-8 title and numeric version");
    f.set(valid);
    f.exec("BEGIN EXCLUSIVE");
    require(f.read().empty(), "locked database reused previous result");
    f.exec("ROLLBACK");
    require(f.read() == wide(second), "recovery after a lock");
    f.exec("DROP TABLE settings");
    require(f.read().empty(), "missing settings table");
    f.exec("CREATE TABLE settings(scope TEXT, key TEXT, value TEXT)");
    f.set(valid);
    f.set("{}");
    require(f.read().empty(), "duplicate setting, only one parseable");
}

using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void stress() {
    const auto start = Clock::now();
    const string both = route(first) + "," + route(second);
    const string layouts[] = {state(both, first), state(both, second)};
    const std::wstring ids[] = {wide(first), wide(second)};
    Fixture f;
    f.init();
    f.exec("PRAGMA synchronous=OFF");
    f.exec("WITH RECURSIVE seq(n) AS (VALUES(1) UNION ALL SELECT n+1 FROM seq WHERE n<20000)"
           " INSERT INTO settings SELECT 'atom','thread-tab-routes-v1:noise-'||n,'{}' FROM seq");
    std::cout << "WinSQLite3 " << sqlite3_libversion() << " | 20000 unrelated keys\n";

    for (size_t i = 0; i < layouts[0].size(); ++i) {
        f.set(layouts[0].substr(0, i));
        require(f.read().empty(), "partially written layout accepted");
    }
    f.set(layouts[0]);
    auto lockStart = Clock::now();
    f.exec("BEGIN EXCLUSIVE");
    for (int i = 0; i < 128; ++i) require(f.read().empty(), "stale value during exclusive lock");
    f.exec("ROLLBACK");
    require(f.read() == ids[0], "lock recovery");
    std::cout << "truncated=" << layouts[0].size() << " locked=128 recovery=1 lock_ms=" << elapsed(lockStart) << '\n';

    string many;
    for (int i = 1; i <= 19000; ++i) {
        many += R"({"tabId":"sidechat:dummy-)" + std::to_string(i) + R"(","kind":"file"},)";
        if (i != 1000 && i != 4000 && i != 10000 && i != 19000) continue;
        auto layout = state(many + route(second), second);
        f.set(layout);
        auto t = Clock::now();
        for (int n = 0; n < 3; ++n) require(f.read() == ids[1], "large route list");
        std::cout << "noise=" << i << " bytes=" << layout.size() << " reads=3 avg_ms=" << elapsed(t)/3 << '\n';
    }
    auto limit = layouts[0];
    limit.resize(1048576, ' ');
    f.set(limit);
    require(f.read() == ids[0], "1 MiB layout");
    f.set(limit + " ");
    require(f.read().empty(), "layout above 1 MiB");

    f.set(layouts[0]);
    require(f.read() == ids[0], "resource warm-up");
    DWORD handles = 0, after = 0;
    require(GetProcessHandleCount(GetCurrentProcess(), &handles) != 0, "count handles");
    const auto bytes = sqlite3_memory_used();
    auto t = Clock::now();
    for (int i = 0; i < 1024; ++i) require(f.read() == ids[0], "repeat read");
    const auto growth = sqlite3_memory_used() - bytes;
    require(GetProcessHandleCount(GetCurrentProcess(), &after) != 0, "recount handles");
    std::cout << "repeat=1024 ms=" << elapsed(t) << " handles=" << handles << "->" << after
              << " sqlite_bytes=" << bytes << " sqlite_delta_bytes=" << growth << '\n';
    require(after == handles && growth == 0, "retained handles or SQLite allocations");

    // Only the fixture writer may wait for locks. The actual reader remains nonblocking.
    f.exec("PRAGMA busy_timeout=3000");
    bool wal = false;
    const auto checkMode = [](void* out, int count, char** row, char**) {
        *static_cast<bool*>(out) = count == 1 && row[0] && std::string_view(row[0]) == "wal";
        return 0;
    };
    require(sqlite3_exec(f.db, "PRAGMA journal_mode=WAL", checkMode, &wal, nullptr) == SQLITE_OK && wal,
            "fixture requires WAL");
    f.exec("PRAGMA synchronous=NORMAL");
    const string hidden = "cccccccc-0000-1111-2222-333333333333";
    const string other = "dddddddd-0000-1111-2222-333333333333";
    auto pending = replace(state(route(hidden), hidden), second, hidden);
    f.set(replace(pending, owner, other), "atom", other);
    require(f.read(other) == wide(hidden), "unrelated owner is not a valid control");
    f.set(pending);
    require(f.read() == wide(hidden), "uncommitted sentinel is not a valid control");
    f.set(layouts[0]);

    // Even phases identify a committed tab. Odd phases cover the instant of COMMIT.
    // During a boundary read either tab is valid, but never the uncommitted sentinel.
    constexpr int switches = 1200, workers = 4, polls = 1500;
    std::atomic<int> phase{0};
    std::atomic<int> matched{0}, overlapping{0}, unavailable{0}, wrong{0};
    std::vector<std::future<void>> readers;
    t = Clock::now();
    for (int i = 0; i < workers; ++i) {
        readers.emplace_back(std::async(std::launch::async, [&] {
            for (int n = 0; n < polls; ++n) {
                const int before = phase.load();
                const auto actual = f.read();
                const int end = phase.load();
                if (actual.empty()) ++unavailable;
                else if (actual != ids[0] && actual != ids[1]) ++wrong;
                else if (before != end || (before & 1)) ++overlapping;
                else if (actual != ids[(before / 2) % 2]) ++wrong;
                else ++matched;
            }
        }));
    }
    for (int i = 1; i <= switches; ++i) {
        f.exec("BEGIN IMMEDIATE");
        f.set(pending);
        require(f.read() == ids[(i - 1) % 2], "uncommitted layout visible or old tab lost");
        f.set(layouts[i % 2]);
        phase = 2*i - 1;
        f.exec("COMMIT");
        phase = 2*i;
    }
    for (auto& reader : readers) reader.get();
    std::cout << "WAL switches=" << switches << " isolation_reads=" << switches << " parallel=" << workers*polls
              << " stable=" << matched << " boundary=" << overlapping << " empty=" << unavailable
              << " wrong=" << wrong << " ms=" << elapsed(t) << '\n';
    require(wrong == 0 && matched > 0 && overlapping > 0, "unsafe or unexercised concurrent reads");
    require(f.read() == ids[switches % 2] && f.read(other) == wide(hidden), "post-switch owners");
    require(sqlite3_close(f.db) == SQLITE_OK, "close writer");
    f.db = nullptr;
    require(fs::remove(f.path) && fs::is_empty(f.root), "reader retained a fixture file");
    std::cout << "PASS | synthetic route stress total_ms=" << elapsed(start) << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 1 || (argc == 2 && string(argv[1]) == "--stress"), "usage: side_route_test [--stress]");
        test();
        std::cout << "PASS | local side chat, active tab, parent, split visibility, malformed data and lock recovery\n";
        if (argc == 2) stress();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL | " << e.what() << '\n';
        return 1;
    }
}
