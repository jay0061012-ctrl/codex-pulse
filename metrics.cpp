#include "metrics.hpp"
#include "json.hpp"
#include <bcrypt.h>
#include <wincrypt.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <utility>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")

namespace pulse {
namespace {
using json::Node;
using std::wstring;
using std::string_view;
namespace fs = std::filesystem;

// Parse Codex ISO 8601 timestamps without converting every line to UTF-16.
// Fractions finer than one millisecond have the same precision as the UI.
std::optional<int64_t> timestamp(string_view s) {
    if (s.size() < 19 || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') ||
        s[13] != ':' || s[16] != ':') return {};
    auto digits = [&](size_t first, size_t count) {
        int n = 0;
        for (size_t i = first; i < first + count; ++i) {
            if (i >= s.size() || s[i] < '0' || s[i] > '9') return -1;
            n = n * 10 + (s[i] - '0');
        }
        return n;
    };
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(digits(0,4));
    st.wMonth = static_cast<WORD>(digits(5,2));
    st.wDay = static_cast<WORD>(digits(8,2));
    st.wHour = static_cast<WORD>(digits(11,2));
    st.wMinute = static_cast<WORD>(digits(14,2));
    st.wSecond = static_cast<WORD>(digits(17,2));
    size_t i = 19;
    if (i < s.size() && s[i] == '.') {
        ++i;
        int scale = 100;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            st.wMilliseconds += static_cast<WORD>((s[i++] - '0') * scale);
            scale /= 10;
        }
    }
    int minutes = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        int sign = s[i++] == '+' ? 1 : -1;
        int h = digits(i, 2);
        i += 2;
        if (i < s.size() && s[i] == ':') ++i;
        int m = digits(i, 2);
        if (h < 0 || h > 14 || m < 0 || m > 59) return {};
        i += 2;
        minutes = sign * (60*h + m);
    } else if (i < s.size() && (s[i] == 'Z' || s[i] == 'z')) ++i;
    FILETIME ft{};
    if (i != s.size() || st.wYear > 9999 || !SystemTimeToFileTime(&st, &ft)) return {};
    const auto ticks = (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    return (ticks - 116444736000000000LL) / 10000 - 60000LL * minutes;
}

// Prefer the session's own property to same-named fields in tool schemas.
// Keep the legacy lookup for nested or partially elided header formats.
Node headerString(Node p, string_view key, string_view literal) {
    auto field = p[key];
    return field.raw().empty() ? p.findLiteral(literal) : field;
}

// Preserve the account grouping used by earlier builds without retaining
// the two raw identifiers in the catalog or a dashboard snapshot.
wstring accountKey(Node p) {
    auto key = json::utf8(headerString(p,"creator_account_id","\"creator_account_id\"").str() + L"|" +
                          headerString(p,"creator_user_id","\"creator_user_id\"").str());
    if (key == "|") return {};
    unsigned char digest[32]{};
    const auto status = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
        reinterpret_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), digest, sizeof(digest));
    SecureZeroMemory(key.data(), key.size());
    wchar_t encoded[45]{};
    DWORD size = 45;
    if (status < 0 || !CryptBinaryToStringW(digest, sizeof(digest), CRYPT_STRING_BASE64 |
            CRYPT_STRING_NOCRLF, encoded, &size)) throw std::runtime_error("account grouping failed");
    return encoded;
}

Tokens tokens(Node m) {
    Tokens t;
    t.Input = std::max<int64_t>(0, m["input_tokens"].integer());
    t.Output = std::max<int64_t>(0, m["output_tokens"].integer());
    t.Cached = std::clamp<int64_t>(m["cached_input_tokens"].integer(), 0, t.Input);
    t.Reason = std::clamp<int64_t>(m["reasoning_output_tokens"].integer(), 0, t.Output);
    return t;
}

wstring label(const wstring& title, const wstring& model, const wstring& id) {
    return !title.empty() ? title : (model.empty() ? L"Codex" : model) + L" · " + id.substr(0, 8);
}

// Normalize the recorded path lexically. Do not open project folders or
// resolve links, mapped drives or network shares on every refresh.
wstring directory(wstring path) {
    if (path.empty() || path.find(L'\0') != wstring::npos) return {};
    if (path.front() == L'/' && path.compare(0, 2, L"//") != 0) {
        while (path.size() > 1 && path.back() == L'/') path.pop_back();
        return path;
    }
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.compare(0, 4, L"\\\\?\\") == 0) {
        path.erase(0, 4);
        if (_wcsnicmp(path.c_str(), L"UNC\\", 4) == 0) path.replace(0, 4, L"\\\\");
    }
    const fs::path p(path);
    if (!p.is_absolute()) return {};
    auto normalized = p.lexically_normal();
    if (!normalized.has_filename() && normalized.has_relative_path())
        normalized = normalized.parent_path();
    return normalized.native();
}

struct DirectoryLess {
    bool operator()(std::wstring_view a, std::wstring_view b) const {
        if (a.empty() || b.empty() || a.front() == L'/' || b.front() == L'/') return a < b;
        return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                    static_cast<int>(b.size()), TRUE) == CSTR_LESS_THAN;
    }
};

} // namespace

std::vector<const Workspace*> View::RankedWorkspaces(UsagePeriod period) const {
    std::vector<const Workspace*> rows;
    for (const auto& w : Workspaces)
        if (w.Usage[period].Requests) rows.push_back(&w);
    std::sort(rows.begin(), rows.end(), [period](auto a, auto b) {
        const auto x = a->Usage[period].Sum.Total(), y = b->Usage[period].Sum.Total();
        return x == y ? a->Path < b->Path : x > y;
    });
    return rows;
}

wstring View::Scope() const {
    return Manual ? L"已锁定会话" : !Desktop ? L"最近活动" : Current ? L"当前对话" : L"等待当前对话";
}
wstring Log::Label() const { return label(Title, Model, Id); }
wstring Choice::Label() const { return label(Title, Model, Id); }

void Tokens::Add(const Tokens& t) {
    Input += t.Input;
    Cached += t.Cached;
    Output += t.Output;
    Reason += t.Reason;
}

std::shared_ptr<Log> Log::Snapshot() const {
    // Only the foreground conversation crosses to the UI. Keep the reader's
    // dedup index, weekly history and dispatch graph off the UI thread.
    auto s = std::make_shared<Log>();
    s->FilePath = FilePath; s->Id = Id; s->Account = Account; s->Directory = Directory;
    s->Model = Model; s->Title = Title; s->Effort = Effort;
    s->Archived = Archived; s->Child = Child; s->Cli = Cli; s->Running = Running;
    s->Offset = Offset; s->At = At; s->Context = Context; s->Window = Window;
    s->Started = Started; s->Elapsed = Elapsed; s->FinishedOutput = FinishedOutput;
    s->Commands = Commands; s->Mcp = Mcp; s->Other = Other;
    s->Replies = Replies; s->Users = Users; s->Thinking = Thinking;
    s->Turns = Turns; s->Completed = Completed; s->Errors = Errors;
    s->Samples = Samples; s->Ttft = Ttft; s->Quota = Quota;
    s->Compressions = Compressions; s->Sum = Sum; s->Last = Last;
    s->GenSeconds = GenSeconds; s->GenOutput = GenOutput;
    s->ParentId = ParentId; s->AgentPath = AgentPath; s->EndState = EndState; s->ForkedFrom = ForkedFrom;
    s->Route = Route; s->PreviousIssue = PreviousIssue; s->PreviousChange = PreviousChange;
    s->HistoryLines = HistoryLines; s->LineNumber = LineNumber;
    return s;
}

void Log::Identify(const wstring& model) {
    if (model.empty()) return;
    if (!Model.empty() && model != Model) {
        Window = startedWindow;
        Context = 0;
        Last = {};
    }
    if (startedWindow > 0) Window = startedWindow;
    startedWindow = 0;
    Model = model;
}

ResponseKey::ResponseKey(const wstring& id) {
    Packed bytes{};
    const bool uuid = id.size() == 36;
    if (!uuid && id.size() != 55) { value = id; return; }
    // UUIDs contain 32 hexadecimal digits; the longer form has a 5-byte
    // ASCII prefix and 50 hexadecimal digits. Keep their lengths distinct.
    bytes[0] = static_cast<unsigned char>(id.size());
    size_t n = 1;
    int high = -1;
    for (size_t i = 0; i < id.size(); ++i) {
        wchar_t ch = id[i];
        if (!uuid && i < 5) {
            if (ch > 127) { value = id; return; }
            bytes[n++] = static_cast<unsigned char>(ch);
            continue;
        }
        if (uuid && (i==8 || i==13 || i==18 || i==23)) {
            if (ch != L'-') { value = id; return; }
            continue;
        }
        int digit = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
        if (digit < 0) { value = id; return; }
        if (high < 0) high = digit;
        else {
            bytes[n++] = static_cast<unsigned char>((high << 4) | digit);
            high = -1;
        }
    }
    value = bytes;
}

size_t ResponseKey::hash() const noexcept {
    if (auto bytes = std::get_if<Packed>(&value))
        return std::hash<string_view>{}({reinterpret_cast<const char*>(bytes->data()), bytes->size()});
    return std::hash<wstring>{}(std::get<wstring>(value));
}

// Each slot holds a one-based sample index, so reallocation of the sample
// vector does not invalidate it. A zero slot terminates the lookup.
static size_t responseSlot(const std::vector<size_t>& table, const std::vector<Sample>& samples,
                           const ResponseKey& id) {
    size_t slot = id.hash() & (table.size() - 1);
    while (table[slot] && samples[table[slot] - 1].Id != id)
        slot = (slot + 1) & (table.size() - 1);
    return slot;
}

bool Log::Seen(const ResponseKey& id) const {
    return !seen.empty() && seen[responseSlot(seen, Samples, id)] != 0;
}

void Log::Add(const Tokens& t, ResponseKey id, int64_t at, bool current) {
    if (Samples.size()*3 >= seen.size()*2) {
        size_t capacity = std::max<size_t>(8, seen.size()*2);
        while (Samples.size()*3 >= capacity*2) capacity *= 2;
        seen.assign(capacity, 0);
        for (size_t i = 0; i < Samples.size(); ++i)
            seen[responseSlot(seen, Samples, Samples[i].Id)] = i + 1;
    }
    auto& slot = seen[responseSlot(seen, Samples, id)];
    if (slot) return;
    int64_t from = modelStart > 0 ? modelStart : boundary;
    double seconds = current && t.Output > 0 && from > 0 && at - from >= 150 && from >= lastEvent
                     ? (at - from) / 1000.0 : 0;
    Samples.push_back({at, std::move(id), t, seconds, modelStart == 0});
    slot = Samples.size();
    Sum.Add(t);
    if (!current) return;
    Last = t;
    Context = t.Total();
    turnOutput += t.Output;
    if (seconds > 0) {
        GenSeconds += seconds;
        GenOutput += static_cast<double>(t.Output);
    }
    boundary = lastEvent = at;
    modelStart = 0;
}

void Log::Line(std::wstring_view wide) {
    Line(json::utf8(wide));
}

void Log::Line(string_view bytes) {
    if (bytes.substr(0, 3) == "\xef\xbb\xbf") bytes.remove_prefix(3);
    Node row(bytes);
    auto kind = row["type"].raw();
    if (kind.empty() || kind == "world_state") return;
    auto p = row["payload"];
    if (!p.object()) return;
    if (kind == "response_item") {
        if (Running && p["type"].raw() == "configuration_update") {
            auto effort = p["reasoning"]["effort"].str();
            if (!effort.empty()) {
                Route.Update = ModelChoice::FromRequest(L"", effort);
                Effort = Route.Config().Effort;
            }
        }
        return;
    }
    auto type = kind == "event_msg" ? p["type"].raw() : kind;
    if (type == "session_meta") {
        if (!Account.empty()) return;
        Account = accountKey(p);
        Id = p["id"].str();
        // '?' is outside the Base64 alphabet of account hashes. An unknown
        // account must never put unrelated sessions in a common bucket.
        if (Account.empty()) Account = L"?" + (Id.empty() ? FilePath : Id);
        Directory = directory(p["cwd"].str());
        auto source = p["source"].raw();
        auto sub = headerString(p,"thread_source","\"thread_source\"").raw();
        Child = (!sub.empty() && sub != "user" && sub != "agent_created_thread") ||
                p.findLiteral("\"subagent\"").object();
        if (Child) {
            ParentId = p.findLiteral("\"parent_thread_id\"").str();
            AgentPath = p.findLiteral("\"agent_path\"").str();
            HistoryLines = p.findLiteral("\"subagent_history_start_ordinal\"").integer();
        } else if (sub == "user") {
            // forked_from_ordinal_exclusive belongs to the parent file.
            // Unlike a subagent history marker it is not a local offset.
            ForkedFrom = p["forked_from_id"].str();
            if (!ForkedFrom.empty()) {
                if (p["attached_thread"].isFalse()) ForkedFrom.clear();
                else inheritedFork = p["forked_from_ordinal_exclusive"].integer() > 0;
            }
        }
        Cli = source == "exec" || source == "cli";
        return;
    }
    if (type == "turn_context") {
        if (!Belongs(p["turn_id"].str())) return;
        if (Directory.empty()) Directory = directory(p["cwd"].str());
        ModelChoice choice(p["model"].str(), p["effort"].str());
        Route.Configure(choice, true);
        Identify(choice.Model);
        Effort = Route.Config().Effort;
        return;
    }
    if (type == "thread_settings_applied") {
        auto settings = p["thread_settings"];
        ApplySettings(p["thread_id"].str(),
                      ModelChoice(settings["model"].str(), settings["reasoning_effort"].str()));
        return;
    }
    if (type == "model_reroute" || type == "model_rerouted") {
        auto thread = p["thread_id"].str();
        if ((!thread.empty() && thread != Id) || !Belongs(p["turn_id"].str())) return;
        Route.Redirected = true;
        if (auto stamp = timestamp(row["timestamp"].raw())) Route.RedirectAt = *stamp;
        Route.From = ModelChoice(p["from_model"].str(), L"");
        Route.To = ModelChoice(p["to_model"].str(), L"");
        return;
    }
    if (type != "task_started" && type != "task_complete" && type != "turn_aborted" &&
        type != "item_completed" && type != "token_usage_record" && type != "token_count" &&
        type != "compacted") return;
    auto stamp = timestamp(row["timestamp"].raw());
    if (!stamp) return;
    int64_t at = *stamp;
    if ((type == "turn_aborted" || type == "task_complete") && !Belongs(p["turn_id"].str())) return;
    wstring thread;
    if (type == "token_usage_record" || type == "token_count" || type == "task_started" ||
        type == "compacted" || type == "task_complete" || type == "turn_aborted") {
        thread = p["thread_id"].str();
        if (!thread.empty() && thread != Id) return;
    }
    if (type == "token_count") {
        if (!Belongs(p["turn_id"].str())) return;
        // A positive parent ordinal is evidence of inherited history. An
        // anonymous snapshot before the first local event is not a request.
        if (inheritedFork && thread.empty() && !Turns && Samples.empty()) return;
    }
    At = std::max(at, At);
    if (type == "task_started") {
        BeginRoute(p["turn_id"].str(), p["root_turn_id"].str(), at);
        Effort = Route.Applied.Effort;
        ++Turns;
        Running = true;
        Started = boundary = at;
        modelStart = turnOutput = 0;
        startedWindow = p["model_context_window"].integer();
        if (!Route.Applied.Model.empty()) Identify(Route.Applied.Model);
        if (Model.empty() && startedWindow > 0) Window = startedWindow;
        return;
    }
    if (type == "turn_aborted") { Running = false; EndState = L"已中断"; return; }
    if (type == "compacted") {
        if (kind == "compacted") ++Compressions;
        Context = modelStart = 0;
        Last = {};
        boundary = at;
        return;
    }
    if (type == "task_complete") {
        Running = false;
        EndState = L"已完成";
        auto duration = p.findLiteral("\"duration_ms\"").integer();
        auto ttft = p.findLiteral("\"time_to_first_token_ms\"").integer();
        if (ttft > 0) Ttft.push_back(ttft);
        if (duration > 0 && turnOutput > 0) {
            Elapsed += duration;
            FinishedOutput += turnOutput;
        }
        ++Completed;
        return;
    }
    if (type == "item_completed") {
        auto item = p["item"];
        auto name = item["type"].raw();
        if (name == "SubAgentActivity") {
            Activity(p["thread_id"].str(), p["turn_id"].str(), item["agent_thread_id"].str(),
                     item["kind"].str(), item["agent_path"].str(),
                     ModelChoice::FromRequest(item["model"].str(), item["reasoning_effort"].str()), at);
        } else if (name == "UserMessage") ++Users;
        else if (name == "Reasoning" || name == "AgentMessage") {
            if (name == "AgentMessage") ++Replies; else ++Thinking;
            auto t = item.findLiteral("\"started_at_ms\"").integer();
            if (t >= boundary && t > 0 && t <= at && (!modelStart || t < modelStart)) modelStart = t;
        } else if (name == "CommandExecution" || name == "FileChange") {
            ++Commands; boundary = at;
        } else if (name == "McpToolCall") {
            ++Mcp; boundary = at;
        } else if (name == "Extension" || (name.size() >= 4 && name.substr(name.size()-4) == "Call") ||
                   name == "WebSearch" || name == "ImageGeneration" || name == "ImageView") {
            ++Other; boundary = at;
        }
        return;
    }
    if (type == "token_usage_record") {
        const auto usage = p["usage"];
        if (!usage.object()) return;
        const auto t = tokens(usage);
        if (!t.Input && !t.Output) return; // Do not claim the ID of a later valid record.
        if (!records && !Samples.empty()) {
            Samples.clear();
            seen.clear();
            Sum = {};
            GenOutput = GenSeconds = 0;
            turnOutput = 0;
        }
        records = true;
        auto id = p["response_id"].str();
        ResponseKey key = id.empty() ? ResponseKey(Id + L":" + std::to_wstring(at)) : ResponseKey(id);
        if (Seen(key)) return;
        auto turn = p["turn_id"].str();
        bool current = Belongs(turn);
        if (current) {
            auto model = p["model"].str();
            RecordResponse(model, thread, turn, id, p["system_fingerprint"].str(), at);
            Identify(model);
        }
        Add(t, std::move(key), at, current);
        return;
    }

    auto q = p["rate_limits"];
    auto limitId = q["limit_id"].raw();
    if (q.object() && (limitId.empty() || limitId == "codex")) {
        Limits l{at, q["plan_type"].str(), {}};
        for (auto key : {"primary", "secondary"}) {
            auto m = q[key];
            auto minutes = m["window_minutes"].integer();
            double used;
            if (minutes < 1 || !m["used_percent"].number(used)) continue;
            WindowLimit x{minutes, m["resets_at"].integer(), std::clamp(100 - used, 0.0, 100.0)};
            l.Values.push_back(x);
            if (x.Minutes == 10080 && x.Reset > 0) Weekly.push_back({at/1000, x.Reset, 100 - x.Remaining});
        }
        if (!l.Values.empty() && (!Quota || at >= Quota->At)) Quota = std::move(l);
    }
    auto info = p["info"];
    if (info.object()) {
        // Quota snapshots above have their own clock. A delayed count
        // cannot move the current response/window back to an older turn.
        if (at < Started || at < lastEvent || at < countAt) return;
        auto last = tokens(info["last_token_usage"]);
        if (records && (last.Input || last.Output) &&
            (last.Input != Last.Input || last.Output != Last.Output)) return;
        countAt = at;
        auto w = info["model_context_window"].integer();
        if (w > 0) { Window = w; startedWindow = 0; }
        auto total = info["total_token_usage"]["total_tokens"].integer();
        if (!records && total > lastCumulative && last.Total() > 0)
            Add(last, Id + L"-" + std::to_wstring(total), at);
        if (last.Total() > 0) Context = last.Total();
        lastCumulative = total;
    }
    if (modelStart == 0) boundary = at;
}

namespace {

struct File {
    HANDLE handle;
    BY_HANDLE_FILE_INFORMATION info{};
    int64_t length = -1;
    explicit File(const wstring& path)
        : handle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE |
                 FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {
        if (handle != INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle, &info))
            length = (static_cast<int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    }
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};

struct FileCursor {
    int64_t pos{};
    std::string pending;

    // Inline images and tool output may span many buffers. The fields we
    // need are at the start, or at the end after a long text/metadata field.
    static constexpr size_t head = 16384, tail = 2048;
    size_t limit = head;
    static bool structured(string_view first) {
        if (first.substr(0,3) == "\xef\xbb\xbf") first.remove_prefix(3);
        auto row = Node(first);
        auto kind = row["type"].raw();
        if (kind == "event_msg") kind = row["payload"]["type"].raw();
        return kind == "session_meta" || kind == "token_usage_record" || kind == "token_count";
    }
    void append(string_view chunk) {
        if (pending.empty()) limit = head;
        auto fill = [&] {
            if (pending.size() >= limit) return;
            size_t n = std::min(limit - pending.size(), chunk.size());
            pending.append(chunk.data(), n);
            chunk.remove_prefix(n);
        };
        fill();
        if (limit == head && pending.size() == head) {
            // A session header may place the owner between long tool
            // schemas and instructions. Preserve structured records intact
            // up to 1 MiB without enlarging the ordinary transcript buffer.
            if (structured(pending)) {
                limit = 1024 * 1024;
                fill();
            }
        }
        if (chunk.empty()) return;
        if (chunk.size() >= tail) {
            pending.resize(limit);
            chunk.remove_prefix(chunk.size() - tail);
        } else if (pending.size() + chunk.size() > limit + tail) {
            pending.erase(limit, pending.size() + chunk.size() - limit - tail);
        }
        pending.append(chunk.data(), chunk.size());
    }
};

using Buffer = std::array<char, 131072>;
struct ScanResult {
    bool changed = false;
    DWORD buffered = 0;
};

// Keep the physical cursor separate from the last committed newline. A
// polling tick that sees a partial line need not read the same bytes again.
template<class Consume>
ScanResult scan(const File& f, FileCursor& cursor, Buffer& buffer, Consume consume) {
    if (f.length <= cursor.pos) return {};
    LARGE_INTEGER start{};
    start.QuadPart = cursor.pos;
    if (!SetFilePointerEx(f.handle, start, nullptr, FILE_BEGIN)) throw std::runtime_error("seek");
    ScanResult result;
    while (cursor.pos < f.length) {
        DWORD count = 0;
        DWORD request = static_cast<DWORD>(std::min<int64_t>(buffer.size(), f.length - cursor.pos));
        if (!ReadFile(f.handle, buffer.data(), request, &count, nullptr)) throw std::runtime_error("read");
        if (!count) break;
        result.buffered = count;
        const char* p = buffer.data();
        const char* end = p + count;
        while (p < end) {
            auto eol = static_cast<const char*>(std::memchr(p, '\n', end - p));
            string_view part(p, (eol ? eol : end) - p);
            cursor.pos += static_cast<int64_t>(part.size()) + (eol ? 1 : 0);
            if (!eol) { cursor.append(part); break; }
            if (cursor.pending.empty() && (part.size() <= FileCursor::head + FileCursor::tail ||
                FileCursor::structured(part.substr(0, FileCursor::head))))
                consume(part, cursor.pos);
            else {
                cursor.append(part);
                consume(cursor.pending, cursor.pos);
                cursor.pending.clear();
            }
            result.changed = true;
            p = eol + 1;
        }
    }
    // Avoid retaining a large allocation per file after a split image.
    if (cursor.pending.empty() && cursor.pending.capacity() > 1024) std::string{}.swap(cursor.pending);
    return result;
}

struct Entry {
    Log log;
    FileCursor cursor;
    FILETIME created{}, written{};
    DWORD volume{};
    uint64_t fileId{};
    size_t checkpoint{};
    bool present = false, readable = false;

    // Truncate + rewrite can finish between two polls, even with the same
    // file ID and length. Check the previous prefix including any partial
    // line. For long files bound this to the header and the last 4 KiB.
    static constexpr int64_t probeSize = 8192;
    static size_t probe(const File& f, int64_t pos, Buffer& buffer, DWORD buffered = 0) {
        auto read = [&](int64_t offset, DWORD n, char* dst) {
            LARGE_INTEGER where{};
            where.QuadPart = offset;
            DWORD count{};
            if (!SetFilePointerEx(f.handle, where, nullptr, FILE_BEGIN) ||
                !ReadFile(f.handle, dst, n, &count, nullptr) || count != n)
                throw std::runtime_error("rollout continuity");
        };
        // On a single read of the entire file, use the exact bytes we just
        // parsed. The two ranges overlap for files slightly over 8 KiB.
        if (pos == buffered) {
            if (pos > probeSize)
                std::memmove(buffer.data() + probeSize/2, buffer.data() + pos - probeSize/2, probeSize/2);
        } else if (pos <= probeSize) read(0, static_cast<DWORD>(pos), buffer.data());
        else {
            read(0, probeSize/2, buffer.data());
            read(pos - probeSize/2, probeSize/2, buffer.data() + probeSize/2);
        }
        return std::hash<string_view>{}({buffer.data(), static_cast<size_t>(std::min(pos,probeSize))});
    }

    bool update(const File& f, Buffer& buffer, bool active = false) {
        const auto& info = f.info;
        const uint64_t identity = (uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
        bool reset = !readable || fileId != identity || volume != info.dwVolumeSerialNumber ||
                     CompareFileTime(&created, &info.ftCreationTime) || f.length < cursor.pos;
        readable = false;
        if (!reset && cursor.pos) {
            const bool modified = CompareFileTime(&written, &info.ftLastWriteTime) != 0;
            if (f.length == cursor.pos && modified && cursor.pos > probeSize) reset = true;
            // An open writer may not publish a new timestamp until close.
            // Recheck the same bounded prefix and tail for visible chats,
            // including files whose history already exceeds 8 KiB.
            else if (active || f.length != cursor.pos || modified)
                reset = probe(f, cursor.pos, buffer) != checkpoint;
        }
        if (reset) {
            Log next;
            next.FilePath = std::move(log.FilePath);
            next.Archived = log.Archived;
            log = std::move(next);
            cursor = {};
        }
        const auto previous = cursor.pos;
        const auto result = scan(f, cursor, buffer, [&](string_view line, int64_t offset) {
            // The fork marker is an ordinal of physical lines, including
            // copied parent records, blank lines and events we do not parse.
            ++log.LineNumber;
            if (log.LineNumber > log.HistoryLines && !line.empty()) {
                try { log.Line(line); }
                catch (const std::runtime_error&) { ++log.Errors; }
            }
            log.Offset = offset;
        });
        if (cursor.pos != f.length) throw std::runtime_error("rollout changed during scan");
        if (previous != cursor.pos) checkpoint = probe(f, cursor.pos, buffer, result.buffered);
        created = info.ftCreationTime;
        written = info.ftLastWriteTime;
        volume = info.dwVolumeSerialNumber;
        fileId = identity;
        readable = true;
        return reset || result.changed;
    }

    std::optional<SideUsage> side(const wstring& owner, const wstring& id) const {
        if (!readable || log.Id != id || log.Archived || log.Child || log.Cli || log.ForkedFrom != owner)
            return {};
        return SideUsage{id, log.Sum, log.Last, int64_t(log.Samples.size()), log.Context, log.Window};
    }
};

struct Directory {
    HANDLE find;
    ~Directory() { if (find != INVALID_HANDLE_VALUE) FindClose(find); }
};

template<class Visitor>
void enumerate(const wstring& path, Visitor& visit, int& errors) {
    WIN32_FIND_DATAW item{};
    Directory dir{FindFirstFileExW((path + L"\\*").c_str(), FindExInfoBasic, &item,
                                    FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH)};
    if (dir.find == INVALID_HANDLE_VALUE) {
        auto err = GetLastError();
        if (err != ERROR_PATH_NOT_FOUND && err != ERROR_FILE_NOT_FOUND) ++errors;
        return;
    }
    do {
        const wchar_t* name = item.cFileName;
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(item.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                wcscmp(name, L".") && wcscmp(name, L"..")) enumerate(path + L"\\" + name, visit, errors);
        } else {
            size_t size = wcslen(name);
            if (size >= 14 && !_wcsnicmp(name, L"rollout-", 8) && !_wcsicmp(name + size - 6, L".jsonl"))
                visit(path + L"\\" + name, item);
        }
    } while (FindNextFileW(dir.find, &item));
    if (GetLastError() != ERROR_NO_MORE_FILES) ++errors;
}

// A short-lived open-addressed index for the account-wide union.
// The strings remain in their owning rollout. No extra copies or hash-only
// approximations, including for opaque response IDs that are not GUIDs.
class ResponseIds {
    std::vector<const Sample*> slots;
public:
    explicit ResponseIds(size_t count) {
        size_t capacity = 8;
        while (capacity < count * 2) capacity *= 2;
        slots.resize(capacity);
    }
    bool add(const Sample& sample) {
        auto index = sample.Id.hash() & (slots.size() - 1);
        while (slots[index]) {
            if (slots[index]->Id == sample.Id) return false;
            index = (index + 1) & (slots.size() - 1);
        }
        slots[index] = &sample;
        return true;
    }
};

// Account-scoped thread lookup, including archived parents. If a link is
// missing, retain the highest known directory on this branch.
using Threads = std::unordered_map<std::wstring_view, const Log*>;
const wstring& workspaceFor(const Log& log, const Threads& threads) {
    auto owner = &log;
    auto current = &log;
    for (size_t depth = 0; current->Child && !current->ParentId.empty(); ++depth) {
        if (depth >= threads.size()) return log.Directory; // malformed cycle
        auto it = threads.find(current->ParentId);
        if (it == threads.end()) break;
        current = it->second;
        if (!current->Directory.empty()) owner = current;
    }
    return owner->Directory;
}

void workspaceTotals(View& v, const std::vector<const Log*>& entries, size_t count,
                     int64_t today, int64_t tomorrow, int64_t month) {
    Threads threads;
    for (auto log : entries) {
        if (log->Id.empty()) continue;
        auto [it, inserted] = threads.emplace(log->Id, log);
        if (!inserted && (it->second->Directory.empty() ||
            (it->second->Archived && !log->Archived && !log->Directory.empty()))) it->second = log;
    }
    std::map<std::wstring_view, size_t, DirectoryLess> index;
    auto group = [&](const wstring& path) {
        auto [it, inserted] = index.emplace(path, v.Workspaces.size());
        if (inserted) v.Workspaces.push_back({path});
        return it->second;
    };
    auto preferred = [&](const Log* log) {
        const auto where = threads.find(log->Id);
        return where == threads.end() ? log : where->second;
    };
    const auto& active = workspaceFor(*preferred(v.Current.get()), threads);
    if (!active.empty()) {
        const auto current = group(active);
        v.Workspaces[current].Current = true;
    }

    // Deduplicate once across the account before assigning responses to
    // workspaces. Prefer attributed main logs over child/history copies.
    using Source = std::pair<const Log*, size_t>;
    std::array<std::vector<Source>, 3> sources;
    for (auto log : entries) {
        if (log->Samples.empty()) continue;
        const auto* owner = preferred(log);
        const auto& path = workspaceFor(*owner, threads);
        sources[path.empty() ? 2 : owner->Child ? 1 : 0].emplace_back(log, group(path));
    }
    ResponseIds ids(count);
    for (const auto& batch : sources) for (auto [log, indexInView] : batch) {
        auto& usage = v.Workspaces[indexInView].Usage;
        for (const auto& s : log->Samples) {
            if (s.At >= tomorrow || !ids.add(s)) continue;
            usage[UsageAll].Add(s.T);
            if (s.At >= month) usage[UsageMonth].Add(s.T);
            if (s.At >= today) usage[UsageToday].Add(s.T);
        }
    }
    for (const auto& w : v.Workspaces) for (int i = 0; i < UsagePeriods; ++i)
        v.Account[i].Add(w.Usage[i].Sum, w.Usage[i].Requests);
}

} // namespace

struct Catalog::Storage {
    std::map<wstring, Entry> files;
    std::unordered_map<wstring, wstring> titles;
    Buffer buffer{};
    bool pendingRefresh = false;
    size_t agentCursor = 0;
    int64_t lastIndex = 0;
    FILETIME indexWrite{};

    Entry* sideEntry(const wstring& owner, const wstring& id) {
        if (owner.empty() || id.empty() || owner == id) return nullptr;
        // A desktop account can change between opening a parent and
        // forking the side chat. Match its own header and never merge.
        Entry* match = nullptr;
        for (auto& pair : files) {
            auto& entry = pair.second;
            if (entry.log.Archived || entry.log.Id != id) continue;
            if (match || entry.log.Child || entry.log.Cli || entry.log.ForkedFrom != owner)
                return nullptr;
            match = &entry;
        }
        return match;
    }

    bool readRoute(const wstring& path, const wstring& id) {
        auto it = files.find(path);
        if (it == files.end()) return false;
        auto& entry = it->second;
        const auto& log = entry.log;
        if (log.Id != id || log.Archived) return false;
        File file(path);
        if (file.length < 0) return false;
        auto previous = log.Route.Reply.Model;
        const auto redirected = log.Route.RedirectAt;
        const bool previousChange = log.Route.Change.has_value();
        const int turns = log.Turns;
        try {
            if (!entry.update(file, buffer)) return false;
        } catch (const std::runtime_error&) {
            pendingRefresh = true;
            return false;
        }
        pendingRefresh = true;
        return log.Id != id || turns != log.Turns || previous != log.Route.Reply.Model ||
               redirected != log.Route.RedirectAt || previousChange != log.Route.Change.has_value();
    }

    bool updateTitles(const wstring& home) {
        auto path = (fs::path(home) / L"session_index.jsonl").wstring();
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return false;
        auto size = (static_cast<int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        if (size == lastIndex && !CompareFileTime(&info.ftLastWriteTime, &indexWrite)) return false;
        File file(path);
        if (file.length < 0) return false;
        decltype(titles) next;
        auto add = [&](string_view line, int64_t) {
            if (line.substr(0, 3) == "\xef\xbb\xbf") line.remove_prefix(3);
            Node header(line);
            auto title = header["thread_name"].str();
            for (auto& c : title) if (c == L'\r' || c == L'\n') c = L' ';
            auto start = title.find_first_not_of(L" \t");
            if (start == wstring::npos) return;
            auto len = std::min<size_t>(70, title.find_last_not_of(L" \t") - start + 1);
            if (len && IS_HIGH_SURROGATE(title[start + len - 1])) --len;
            next[header["id"].str()] = title.substr(start, len);
        };
        FileCursor cursor;
        try {
            scan(file, cursor, buffer, add);
            if (!cursor.pending.empty()) add(cursor.pending, cursor.pos);
        } catch (const std::runtime_error&) { return false; }
        lastIndex = file.length;
        indexWrite = info.ftLastWriteTime;
        titles.swap(next);
        return true;
    }
};

Catalog::Catalog(wstring home) : Home(std::move(home)), storage(std::make_unique<Storage>()) {}
Catalog::~Catalog() = default;

bool Catalog::RefreshRoute(const View& shown, const wstring& route) {
    if (shown.Manual || !shown.Current || route.empty() || shown.Current->Id != route) return false;
    auto& db = *storage;
    bool changed = db.readRoute(shown.Current->FilePath, route);
    // Round-robin just the known, running agents. Normal scans discover new
    // rollouts and apply ordinary usage/status updates read by these probes.
    int budget = 8;
    for (size_t i = 0; i < shown.Agents.size() && budget; ++i) {
        if (db.agentCursor >= shown.Agents.size()) db.agentCursor = 0;
        const auto& agent = shown.Agents[db.agentCursor++];
        if (!agent.Running || agent.FilePath.empty()) continue;
        --budget;
        changed |= db.readRoute(agent.FilePath, agent.Id);
    }
    return changed;
}

bool Catalog::Refresh(wstring visibleId, const wstring& sideId) {
    auto& db = *storage;
    bool changed = std::exchange(db.pendingRefresh, false);
    int oldErrors = std::exchange(Errors, 0);
    for (auto& pair : db.files) pair.second.present = false;
    for (bool archived : {false, true}) {
        auto path = (fs::path(Home) / (archived ? L"archived_sessions" : L"sessions")).wstring();
        auto visit = [&](const wstring& name, const WIN32_FIND_DATAW& item) {
            auto [it, fresh] = db.files.try_emplace(name);
            auto& entry = it->second;
            auto& log = entry.log;
            entry.present = true;
            if (fresh) {
                log.FilePath = name;
                log.Archived = archived;
            }
            const bool foreground = !log.Id.empty() && (log.Id == visibleId || log.Id == sideId);
            auto size = (static_cast<int64_t>(item.nFileSizeHigh) << 32) | item.nFileSizeLow;
            // A writer can keep a file open long after appending data. Only
            // trust directory sizes for older, unchanged historical records.
            if (entry.readable && !log.Running && !foreground && log.Offset && size == entry.cursor.pos &&
                !CompareFileTime(&entry.created, &item.ftCreationTime) &&
                !CompareFileTime(&entry.written, &item.ftLastWriteTime)) return;
            File file(name);
            if (file.length < 0) { entry.readable = false; ++Errors; return; }
            try { changed |= entry.update(file, db.buffer, foreground); }
            catch (const std::runtime_error&) { ++Errors; }
        };
        enumerate(path, visit, Errors);
    }
    for (auto i = db.files.begin(); i != db.files.end();) {
        if (!i->second.present) { i = db.files.erase(i); changed = true; }
        else ++i;
    }
    changed |= db.updateTitles(Home);
    return changed || Errors != oldErrors;
}

std::optional<SideUsage> Catalog::ReadSide(const wstring& owner, const wstring& id) const {
    const auto* entry = storage->sideEntry(owner,id);
    return entry ? entry->side(owner,id) : std::nullopt;
}

std::optional<SideUsage> Catalog::RefreshSide(const wstring& owner, const wstring& id) {
    auto& db = *storage;
    auto* entry = db.sideEntry(owner,id);
    if (!entry) return {};
    File file(entry->log.FilePath);
    if (file.length < 0) {
        entry->readable = false;
        db.pendingRefresh = true;
        return {};
    }
    try {
        db.pendingRefresh |= entry->update(file,db.buffer,true);
    } catch (const std::runtime_error&) {
        db.pendingRefresh = true;
        return {};
    }
    return entry->side(owner,id); // Recheck identity after a possible replacement.
}

View Catalog::Read(wstring selected, int64_t nowMs, std::optional<wstring> route,
                   const std::vector<wstring>* visited) {
    auto& db = *storage;
    View v;
    v.Date = LocalDate(nowMs / 1000);
    v.Desktop = route.has_value();
    v.Files = static_cast<int>(db.files.size());
    std::vector<const Log*> entries, chats;
    entries.reserve(db.files.size());
    const Log* visible = nullptr;
    for (auto& pair : db.files) {
        auto& l = pair.second.log;
        entries.push_back(&l);
        if (l.Child || l.At <= 0) continue;
        if (!l.Archived) chats.push_back(&l);
        if (route && !route->empty() && !l.Cli && l.Id == *route && (!visible || visible->Archived))
            visible = &l;
        auto title = db.titles.find(l.Id);
        l.Title = title == db.titles.end() ? L"" : title->second;
    }
    // An unresolved desktop window must never show a different conversation
    // just because another file happens to receive a newer event.
    if (visited && !visible) return v;
    std::sort(chats.begin(), chats.end(), [](auto a, auto b) { return a->At > b->At; });
    if (visible && visible->Archived) chats.insert(chats.begin(), visible);
    if (chats.empty()) return v;
    auto it = std::find_if(chats.begin(), chats.end(), [](auto l) { return !l->Cli; });
    auto recent = it == chats.end() ? chats.front() : *it;
    const auto& account = (visible ? visible : recent)->Account;
    std::unordered_map<std::wstring_view, int> ranks;
    if (visited) {
        int i = 0;
        for (const auto& id : *visited) ranks[id] = i++;
        ranks[visible->Id] = -1;
    }
    const Log* chosen = nullptr;
    for (auto l : chats) {
        if (l->Account != account || (account.empty() && l != (visible ? visible : recent)) ||
            l->Cli || (visited && !ranks.count(l->Id))) continue;
        v.Choices.push_back({l->Title, l->Id, l->Model, l->At, l->Sum, l->Completed});
        if (!selected.empty() && l->Id == selected) chosen = l;
    }
    if (visited) {
        std::stable_sort(v.Choices.begin(), v.Choices.end(), [&](const Choice& a, const Choice& b) {
            return ranks.at(a.Id) < ranks.at(b.Id);
        });
    } else if (v.Choices.empty()) {
        v.Choices.push_back({recent->Title, recent->Id, recent->Model, recent->At,
                             recent->Sum, recent->Completed});
        if (!selected.empty() && selected == recent->Id) chosen = recent;
    }
    v.Manual = chosen != nullptr;
    auto resolved = chosen ? chosen : v.Desktop ? visible : recent;
    if (!resolved) return v;
    v.Current = resolved->Snapshot();
    v.Errors = resolved->Errors;
    v.CollectAgents(*resolved, entries, nowMs);

    const int64_t today = LocalMidnight(v.Date)*1000;
    const int64_t tomorrow = LocalMidnight(ShiftDate(v.Date, 1))*1000;
    const int64_t month = LocalMidnight(v.Date/100*100 + 1)*1000;
    int date = v.Date;
    int64_t start = today, end = tomorrow;
    for (const auto& s : resolved->Samples) {
        if (s.At < month || s.At >= tomorrow) continue;
        if (s.At < start || s.At >= end) {
            date = LocalDate(s.At / 1000);
            start = LocalMidnight(date)*1000;
            end = LocalMidnight(ShiftDate(date, 1))*1000;
        }
        if (s.At >= today) v.Today.Add(s.T);
        v.Month.Add(s.T);
        v.Days[date].Add(s.T);
    }

    size_t count = 0, readings = 0;
    const auto since = LocalMidnight(Week::FirstDay(v.Date, true)) - 7 * 86400LL - 60;
    entries.erase(std::remove_if(entries.begin(), entries.end(),
        [&](auto l) { return l->Account != account || (account.empty() && l != resolved); }), entries.end());
    for (auto l : entries) {
        if (l->Quota && (!v.Quota || l->Quota->At > v.Quota->At)) v.Quota = l->Quota;
        count += l->Samples.size();
        if (l->At >= since * 1000) readings += l->Weekly.size();
    }
    workspaceTotals(v, entries, count, today, tomorrow, month);
    const auto now = nowMs / 1000;
    std::vector<Reading> history;
    history.reserve(readings);
    for (auto l : entries) if (l->At >= since * 1000) for (const auto& p : l->Weekly)
        if (p.At >= since && p.At <= now) history.push_back(p);
    if (!history.empty()) v.QuotaTrend = Week::Trend(history, now);
    if (v.Quota) for (const auto& limit : v.Quota->Values) {
        if (limit.Minutes == 10080) {
            v.Forecast = Week::Build(history, limit, now);
            break;
        }
    }
    return v;
}

} // namespace pulse
