#include "side_route.hpp"
#include "json.hpp"

#include <winsqlite/winsqlite3.h>
#include <memory>

namespace pulse {
namespace {

// A missing system provider or an older SQLite without JSON support must
// disable only this reading. Never load a DLL from the working directory.
struct SQLite {
    HMODULE module = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    ~SQLite() { if (module) FreeLibrary(module); }

    template<class T> T load(const char* name) const {
        return module ? reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
    }
    static constexpr int flags = SQLITE_OPEN_READONLY | SQLITE_OPEN_PRIVATECACHE | SQLITE_OPEN_NOMUTEX;
    decltype(&sqlite3_open_v2) open = load<decltype(open)>("sqlite3_open_v2");
    decltype(&sqlite3_close) close = load<decltype(close)>("sqlite3_close");
    decltype(&sqlite3_prepare_v2) prepare = load<decltype(prepare)>("sqlite3_prepare_v2");
    decltype(&sqlite3_bind_text) bind = load<decltype(bind)>("sqlite3_bind_text");
    decltype(&sqlite3_step) step = load<decltype(step)>("sqlite3_step");
    decltype(&sqlite3_column_text) text = load<decltype(text)>("sqlite3_column_text");
    decltype(&sqlite3_column_bytes) bytes = load<decltype(bytes)>("sqlite3_column_bytes");
    decltype(&sqlite3_finalize) finalize = load<decltype(finalize)>("sqlite3_finalize");

    explicit operator bool() const {
        return open && close && prepare && bind && step && text && bytes && finalize;
    }
};

bool uuid(std::string_view id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        char c = id[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!(c >= 'a' && c <= 'f') && !(c >= '0' && c <= '9')) return false;
    }
    return true;
}

// Copy one bounded record from the exact owner key. Inspect a second row
// even when its layout would be invalid: duplicate settings are ambiguous.
constexpr char lookup[] = R"sql(
    SELECT CASE WHEN length(CAST(value AS BLOB)) BETWEEN 1 AND 1048576 THEN value END
      FROM settings WHERE scope = 'atom' AND key = ?1 LIMIT 2
)sql";

// Evaluate the active ID once, before expanding routes. Extracting it from
// the whole layout inside the tab loop makes large arrays quadratic.
// Reject repeated object keys (including escaped aliases) before SQLite
// and the client can disagree on which copy represents the active tab.
constexpr char query[] = R"sql(
    SELECT CASE WHEN json_type(tab.value, '$.params.attached') = 'true' THEN tab.value END
      FROM (
           SELECT json_extract(?1, '$.topology.right.activeTabId') AS active
            WHERE json_valid(?1)
              AND json_type(?1, '$.version') IN ('integer','real')
              AND json_extract(?1, '$.version') = 1
              AND json_type(?1, '$.routes') = 'array'
              AND json_extract(?1, '$.topology.layoutMode') = 'split'
              AND json_type(?1, '$.topology.rightPanelFullWidth') = 'false'
              AND json_type(?1, '$.topology.right.open') = 'true'
              AND json_type(?1, '$.topology.right.tabIds') = 'array'
              AND NOT EXISTS (SELECT 1 FROM json_tree(?1)
                               WHERE typeof(key) = 'text'
                               GROUP BY parent, key HAVING count(*) > 1)
      ) AS layout CROSS JOIN json_each(?1, '$.routes') AS tab
     WHERE (SELECT count(*) FROM json_each(?1, '$.topology.right.tabIds')
             WHERE type = 'text' AND value = layout.active) = 1
       AND tab.type = 'object'
       AND json_extract(tab.value, '$.tabId') = layout.active
)sql";

using Statement = std::unique_ptr<sqlite3_stmt, decltype(SQLite::finalize)>;

Statement selectFirst(const SQLite& sql, sqlite3* db, const char* command, const std::string& arg) {
    sqlite3_stmt* raw = nullptr;
    const auto rc = sql.prepare(db, command, -1, &raw, nullptr);
    Statement stmt(raw, sql.finalize);
    if (rc != SQLITE_OK ||
        sql.bind(raw, 1, arg.data(), static_cast<int>(arg.size()), SQLITE_STATIC) != SQLITE_OK ||
        sql.step(raw) != SQLITE_ROW) stmt.reset();
    return stmt;
}

std::string readLayout(const SQLite& sql, sqlite3* db, const std::string& key) {
    auto row = selectFirst(sql, db, lookup, key);
    if (!row) return {};
    const auto* value = reinterpret_cast<const char*>(sql.text(row.get(), 0));
    if (!value) return {};
    std::string layout(value, sql.bytes(row.get(), 0));
    if (sql.step(row.get()) != SQLITE_DONE || layout.find('\0') != std::string::npos ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, layout.data(),
                             static_cast<int>(layout.size()), nullptr, 0)) return {};
    return layout;
}

} // namespace

std::wstring ActiveSideRoute(const std::wstring& home, const std::wstring& mainId) {
    const auto main = json::utf8(mainId);
    if (home.empty() || !uuid(main)) return {};
    static const SQLite sql;
    if (!sql) return {};

    // Short-lived read transaction, default zero busy timeout. A lock, a
    // missing file or a changed schema yields no ID until the next poll.
    const auto path = json::utf8(home + L"\\.codex-global-state.sqlite");
    sqlite3* handle = nullptr;
    const int rc = sql.open(path.c_str(), &handle, SQLite::flags, nullptr);
    std::unique_ptr<sqlite3, decltype(sql.close)> db(handle, sql.close);
    if (rc != SQLITE_OK) return {};

    // Finish the read transaction before processing the JSON snapshot.
    const auto layout = readLayout(sql, db.get(), "thread-tab-routes-v1:" + main);
    if (layout.empty()) return {};
    auto statement = selectFirst(sql, db.get(), query, layout);
    if (!statement) return {};
    auto* raw = statement.get();
    const auto* text = reinterpret_cast<const char*>(sql.text(raw, 0));
    if (!text) return {};
    const json::Node tab(std::string_view(text, sql.bytes(raw, 0)));
    const auto params = tab["params"];
    const auto id = params["conversationId"].raw();
    if (tab["kind"].raw() != "local-side-chat" || params["hostId"].raw() != "local" ||
        params["sourceConversationId"].raw() != main || !uuid(id) || id == main ||
        tab["tabId"].raw() != "sidechat:" + std::string(id)) return {};
    auto side = json::wide(id);
    if (sql.step(raw) != SQLITE_DONE) return {};
    return side;
}

} // namespace pulse
