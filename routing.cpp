#include "metrics.hpp"
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <queue>
#include <system_error>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace pulse {
namespace {
using std::wstring;
using std::wstring_view;

bool space(wchar_t c) {
    return c == L' ' || (c >= 9 && c <= 13) || c == 0x85 || c == 0xa0 ||
           c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
           c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
}
wstring_view trim(wstring_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}
bool digit(wchar_t c) { return c >= L'0' && c <= L'9'; }
bool alnum(wchar_t c) {
    return digit(c) || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}
wstring lower(wstring_view value) {
    wstring s(value);
    for (auto& c : s) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    return s;
}
bool validToken(wstring_view value, wstring_view punctuation) {
    if (value.empty() || value.size() > 96 || !alnum(value.front())) return false;
    for (wchar_t c : value)
        if (!alnum(c) && punctuation.find(c) == wstring_view::npos) return false;
    return true;
}
wstring safe(wstring_view value) {
    value = trim(value);
    return validToken(value, L"_./:+-") ? lower(value) : L"";
}
bool strength(wstring_view s) {
    return s == L"low" || s == L"medium" || s == L"high" || s == L"xhigh" ||
           s == L"max" || s == L"none" || s == L"minimal";
}
bool separator(wchar_t c) {
    return space(c) || c == L'·' || c == L'•' || c == L'|' || c == L'/';
}
} // namespace

const ModelChoice ModelChoice::Empty{};

ModelChoice::ModelChoice(wstring_view model, wstring_view setting)
    : ModelChoice(model, setting, false) {}

ModelChoice::ModelChoice(wstring_view model, wstring_view setting, bool request)
    : Model(safe(model)) {
    auto normalized = safe(setting);
    PersistentAlias = request && normalized == L"disabled";
    if (PersistentAlias || normalized == L"persistent") Mode = RunMode::Persistent;
    else if (normalized == L"ultra") Mode = RunMode::Ultra;
    else if (strength(normalized)) {
        Mode = request ? RunMode::Unknown : RunMode::Standard;
        Effort = std::move(normalized);
    }
}
ModelChoice ModelChoice::FromRequest(wstring_view model, wstring_view setting) {
    return ModelChoice(model, setting, true);
}
wstring ModelChoice::Selection() const {
    if (Mode == RunMode::Persistent) return L"persistent";
    if (Mode == RunMode::Ultra) return L"ultra";
    return Effort;
}
bool ModelChoice::Known() const {
    return !Model.empty() || Mode != RunMode::Unknown || !Effort.empty();
}
bool ModelChoice::Same(const ModelChoice& b) const {
    return Model == b.Model && Mode == b.Mode && Effort == b.Effort;
}
bool ModelChoice::ModelDiffers(const ModelChoice& b) const {
    return !Model.empty() && !b.Model.empty() && Model != b.Model;
}
bool ModelChoice::ModeDiffers(const ModelChoice& b) const {
    if (Mode != RunMode::Unknown && b.Mode != RunMode::Unknown) return Mode != b.Mode;
    return (Mode == RunMode::Persistent && !b.Effort.empty()) ||
           (b.Mode == RunMode::Persistent && !Effort.empty());
}
bool ModelChoice::EffortDiffers(const ModelChoice& b) const {
    return !Effort.empty() && !b.Effort.empty() && Effort != b.Effort && !ModeDiffers(b);
}
bool ModelChoice::Differs(const ModelChoice& b) const {
    return ModelDiffers(b) || ModeDiffers(b) || EffortDiffers(b);
}
ModelChoice ModelChoice::WithFallback(const ModelChoice& b) const {
    ModelChoice result = *this;
    if (Model.empty()) result.Model = b.Model;
    if (!ModelDiffers(b) && !ModeDiffers(b)) {
        if (Mode == RunMode::Unknown) result.Mode = b.Mode;
        if (Effort.empty() && result.Mode != RunMode::Persistent) result.Effort = b.Effort;
        result.PersistentAlias |= b.PersistentAlias;
    }
    return result;
}

// Bound work in the UI Automation polling path. The entire label must match
// a model, an optional family name and one recognized preset.
ModelChoice ModelChoice::ParsePicker(wstring_view label) {
    if (label.empty() || label.size() > 100) return {};
    const auto text = lower(trim(label));
    wstring_view s = text;
    if (s.substr(0, 4) != L"gpt-") return {};
    size_t end = 4;
    for (;;) {
        if (end == s.size() || !digit(s[end])) return {};
        while (end < s.size() && digit(s[end])) ++end;
        if (end == s.size() || s[end] != L'.') break;
        ++end;
    }
    while (end < s.size() && s[end] == L'-') {
        const auto start = ++end;
        while (end < s.size() && (alnum(s[end]) || s[end] == L'.')) ++end;
        if (start == end) return {};
    }
    wstring model(s.substr(0, end));
    s.remove_prefix(end);
    if (!s.empty() && space(s.front())) {
        const auto tail = trim(s);
        size_t length = 0;
        while (length < tail.size() && !separator(tail[length])) ++length;
        const auto family = tail.substr(0, length);
        if (family == L"astra" || family == L"sol" || family == L"terra" ||
            family == L"luna" || family == L"codex") {
            model += L'-';
            model += family;
            s = tail.substr(length);
        }
    }
    if (s.empty()) return {model, L""};
    if (!separator(s.front())) return {};
    while (!s.empty() && separator(s.front())) s.remove_prefix(1);
    if (s.substr(0, 5) == L"extra") {
        s.remove_prefix(5);
        while (!s.empty() && (s.front() == L'-' || space(s.front()))) s.remove_prefix(1);
        if (s != L"high") return {};
        s = L"xhigh";
    } else if (s == L"低") s = L"low";
    else if (s == L"中") s = L"medium";
    else if (s == L"高") s = L"high";
    else if (s == L"极高") s = L"xhigh";
    else if (s == L"最高") s = L"max";
    else if (!strength(s) && s != L"persistent" && s != L"ultra") return {};
    return {model, s};
}

ModelChoice TurnRoute::Config() const {
    return Context.WithFallback(Applied).WithFallback(Update);
}
void TurnRoute::Configure(const ModelChoice& value, bool context) {
    auto& old = context ? Context : Applied;
    if (!Prior.Known() && old.Differs(value)) Prior = old;
    old = value.WithFallback(old);
}
void TurnRoute::Response(wstring_view model, int64_t at) {
    LastReplyAt = at;
    Fingerprint.clear();
    Compared = false;
    Reply = {model, L""};
    if (Reply.Model.empty()) {
        ++Unlabelled;
        return;
    }
    ++Responses;
    if (FirstReply.Model.empty()) FirstReply = Reply;
    else if (!OtherReply.Known() && FirstReply.ModelDiffers(Reply)) OtherReply = Reply;
}

// The expected configuration is a pre-send sample or the child's dispatch.
// The user's global preference is only used by View::PreferenceDiffers.
RouteCheck::RouteCheck(TurnRoute turn, const ModelChoice& expected) : Turn(std::move(turn)) {
    Target = expected.WithFallback(Turn.Applied).WithFallback(Turn.Context).WithFallback(Turn.From);
    for (const auto* actual : { &Turn.Applied, &Turn.Context, &Turn.Update, &Turn.Prior,
                                &Turn.FirstReply, &Turn.OtherReply, &Turn.Reply, &Turn.To }) {
        if (!ModelDifference.Known() && Target.ModelDiffers(*actual)) ModelDifference = *actual;
        if (!ModeDifference.Known() && Target.ModeDiffers(*actual)) ModeDifference = *actual;
        if (!EffortDifference.Known() && Target.EffortDiffers(*actual)) EffortDifference = *actual;
    }
    if (!ModelDifference.Known() && Turn.OtherReply.Known()) ModelDifference = Turn.OtherReply;
}
bool RouteCheck::Alert() const {
    return Turn.Redirected || ModelDifference.Known() || ModeDifference.Known() || EffortDifference.Known();
}
bool RouteCheck::HasDifference() const { return Alert() || Turn.Change.has_value(); }
int RouteCheck::Priority() const {
    return Turn.Redirected ? 4 : ModelDifference.Known() ? 3 : Alert() ? 2 : Turn.Change ? 1 : 0;
}
int64_t RouteCheck::NoticeTime(int64_t fallback) const {
    if (Turn.Redirected) return Turn.RedirectAt;
    if (!Alert() && Turn.Change) return Turn.Change->At;
    return fallback;
}
bool RouteCheck::Verified() const {
    return !Alert() && !Target.Model.empty() && !Turn.Reply.Model.empty() && Turn.Unlabelled == 0;
}
wstring RouteCheck::Status() const {
    if (Turn.Redirected) return L"已改路由";
    if (ModeDifference.Known() && EffortDifference.Known())
        return ModelDifference.Known() ? L"多项配置不符" : L"模式与强度不符";
    if (ModeDifference.Known()) return ModelDifference.Known() ? L"模型与模式不符" : L"模式不符";
    if (EffortDifference.Known()) return ModelDifference.Known() ? L"模型与强度不符" : L"强度不符";
    if (ModelDifference.Known()) return L"模型不符";
    if (Turn.Change) return L"指纹变化";
    if (Verified()) return L"记录型号一致";
    if (Turn.Unlabelled > 0) return L"响应缺少型号";
    if (!Turn.Reply.Model.empty()) return L"缺少预期型号";
    return L"待核对响应";
}
bool AgentRoute::Pending() const {
    return (Current || Running) && !Check.HasDifference() && !Check.Verified();
}
wstring AgentRoute::Name() const {
    if (Path.empty()) return Id.substr(0, 12);
    wstring result = Path;
    for (size_t i = 0; (i = result.find(L"/root/", i)) != wstring::npos;) result.erase(i, 6);
    return result;
}

void Log::RecordResponse(const wstring& model, const wstring& threadId, const wstring& turnId,
                         const wstring& responseId, const wstring& stamp, int64_t at) {
    Route.Response(model, at);
    // Only a deduplicated, explicitly attributed usage record supplies a
    // fingerprint. Keep the baseline across turns of the same thread/model.
    const auto& reported = Route.Reply.Model;
    if (reported.empty() || Id.empty() || Route.Id.empty() || responseId.empty() ||
        threadId != Id || turnId != Route.Id) return;
    if (reported != FingerprintModel) {
        LastFingerprint.clear();
        FingerprintModel = reported;
    }
    if (!validToken(stamp, L"_.:-")) return;
    Route.Fingerprint = stamp;
    Route.Compared = !LastFingerprint.empty();
    if (Route.Compared && stamp != LastFingerprint && !Route.Change)
        Route.Change = FingerprintChange{reported, LastFingerprint, stamp, at};
    LastFingerprint = stamp;
}
void Log::BeginRoute(const wstring& turnId, const wstring& rootId, int64_t at) {
    if (RouteCheck(Route, {}).Alert()) PreviousIssue = std::make_shared<const TurnRoute>(Route);
    if (Route.Change) PreviousChange = std::make_shared<const FingerprintChange>(*Route.Change);
    Route = {};
    Route.Id = turnId;
    Route.Root = rootId;
    Route.Started = at;
    Route.Applied = std::exchange(PendingSettings, ModelChoice{});
    EndState.clear();
}
void Log::ApplySettings(const wstring& threadId, const ModelChoice& choice) {
    if (threadId != Id || !choice.Known()) return;
    if (!Running) {
        PendingSettings = choice;
        return;
    }
    Route.Configure(choice, false);
    Identify(choice.Model);
    Effort = Route.Config().Effort;
}
void Log::Activity(const wstring& threadId, const wstring& turnId, const wstring& agentId,
                   const wstring& kind, const wstring& path, const ModelChoice& expected, int64_t at) {
    if (agentId.empty() || agentId == Id || agentId == ParentId || threadId != Id) return;
    if (kind == L"started") {
        Dispatches[agentId] = AgentDispatch{agentId, path, turnId, L"", at, 0, 0, expected};
        return;
    }
    if (kind != L"completed" && kind != L"failed" && kind != L"interrupted" && kind != L"cancelled") return;
    auto it = Dispatches.find(agentId);
    if (it == Dispatches.end()) return;
    auto& entry = it->second;
    entry.Finished = at;
    if (!entry.FirstEnd) entry.FirstEnd = at;
    entry.End = kind == L"completed" ? L"已完成" : kind == L"failed" ? L"失败" : L"已中断";
}
bool Log::Belongs(const wstring& turn) const {
    return turn.empty() || Route.Id.empty() || turn == Route.Id;
}

bool View::PreferenceDiffers() const {
    if(ManualEffort&&!Guard.Model.empty()&&Guard.Model==Picker.Model&&
        Guard.Mode==RunMode::Standard&&Picker.Mode==RunMode::Standard)return false;
    return Guard.Differs(Picker);
}
RouteCheck View::MainRoute() const { return Current ? RouteCheck(Current->Route, Before) : RouteCheck{}; }
bool View::Alert() const {
    if (Current && MainRoute().Alert()) return true;
    return std::any_of(Agents.begin(), Agents.end(), [](const AgentRoute& row) {
        return (row.Current || row.Running) && row.Check.Alert();
    });
}
bool View::FingerprintChanged() const {
    if (Current && Current->Route.Change) return true;
    return std::any_of(Agents.begin(), Agents.end(), [](const AgentRoute& row) {
        return (row.Current || row.Running) && row.Check.Turn.Change;
    });
}
std::optional<RouteCheck> View::PrimaryIssue(const AgentRoute*& agent) const {
    agent = nullptr;
    auto main = MainRoute();
    const RouteCheck* best = main.HasDifference() ? &main : nullptr;
    int64_t bestTime = best ? best->NoticeTime(Current->At) : 0;
    for (const auto& row : Agents) {
        const auto& check = row.Check;
        if (!(row.Current || row.Running) || !check.HasDifference()) continue;
        const auto when = check.NoticeTime(row.At);
        if (!best || check.Priority() > best->Priority() ||
            (check.Priority() == best->Priority() && when > bestTime)) {
            best = &check;
            agent = &row;
            bestTime = when;
        }
    }
    if (!best) return std::nullopt;
    return *best;
}

void View::CollectAgents(const Log& root, const std::vector<const Log*>& records, int64_t now) {
    Agents.clear();
    Agents.reserve(root.Dispatches.size());
    // Index references into the read-only snapshot. Newer live/archived
    // copies supersede older ones before traversing the dispatch graph.
    std::unordered_map<wstring_view, const Log*> children;
    for (const auto* item : records) {
        if (!item || !item->Child || item->Account != root.Account || item->Id.empty()) continue;
        auto& existing = children[item->Id];
        if (!existing || item->At > existing->At) existing = item;
    }
    std::unordered_multimap<wstring_view, const Log*> links;
    for (const auto& child : children) links.emplace(child.second->ParentId, child.second);
    std::unordered_set<wstring_view> seen{root.Id};
    struct Node { const Log* parent; int depth; bool current; };
    std::queue<Node> queue;
    queue.push({&root, 0, true});
    while (!queue.empty()) {
        const auto node = queue.front();
        queue.pop();
        const auto& parent = *node.parent;
        auto visit = [&](const wstring& id, const Log* child, const AgentDispatch* link) {
            if (child && !child->ParentId.empty() && child->ParentId != parent.Id) return;
            if (!seen.emplace(id).second) return;
            const bool reused = child && link && link->FirstEnd > 0 && child->Started > link->FirstEnd;
            const bool pending = !child || (link && child->At + 1000 < link->Start);
            TurnRoute turn = pending ? TurnRoute{} : child->Route;
            auto& row = Agents.emplace_back();
            row.Id = id;
            row.Depth = node.depth + 1;
            row.Resumed = reused;
            if (child) row.Path = child->AgentPath;
            if (link) {
                if (row.Path.empty()) row.Path = link->Path;
                row.Dispatch = link->Expected;
                row.At = std::max(link->Start, link->Finished);
            }
            row.Current = !root.Route.Id.empty() && (!turn.Root.empty() ? turn.Root == root.Route.Id :
                node.current && link && link->ParentTurn == parent.Route.Id);
            row.At = std::max(row.At, turn.RedirectAt);
            if (child) row.At = std::max(row.At, child->At);
            if (!pending) {
                row.FilePath = child->FilePath;
                row.State = child->EndState;
            }
            if (row.State.empty() && link && (!reused || child->Started <= link->Finished)) row.State = link->End;
            const bool fresh = row.At > 0 && now - row.At < 900000;
            row.Running = row.State.empty() && fresh && !pending && child->Running;
            if (row.State.empty()) row.State = row.Running ? L"运行中" : fresh && pending ? L"已派发" : L"状态未明";
            row.Check = RouteCheck(std::move(turn), row.Dispatch);
            if (child) queue.push({child, row.Depth, row.Current});
        };
        for (const auto& entry : parent.Dispatches) {
            const auto found = children.find(entry.first);
            visit(entry.first, found == children.end() ? nullptr : found->second, &entry.second);
        }
        const auto range = links.equal_range(parent.Id);
        for (auto it = range.first; it != range.second; ++it) visit(it->second->Id, it->second, nullptr);
    }
    auto rank = [](const AgentRoute& row) {
        const bool active = row.Current || row.Running;
        return std::make_tuple(active && row.Check.Alert(), active && row.Check.Turn.Change,
                               row.Running, row.Current, row.State == L"已派发", row.At);
    };
    std::sort(Agents.begin(), Agents.end(), [&](const AgentRoute& a, const AgentRoute& b) {
        const auto left = rank(a), right = rank(b);
        return left != right ? left > right : std::tie(a.Path, a.Id) < std::tie(b.Path, b.Id);
    });
}

void PickerHistory::Reset() {
    samples.clear();
    lastDraftSample = 0;
}
void PickerHistory::Navigate(bool fromDraft) {
    if (fromDraft && !samples.empty()) lastDraftSample = samples.back().At;
    else Reset();
}
void PickerHistory::Add(Reading sample) {
    if (sample.Choice.Model.empty() || (!samples.empty() && samples.back().At >= sample.At)) return;
    samples.push_back(std::move(sample));
    while (samples.size() > 32 || samples.back().At - samples.front().At > 5000) samples.pop_front();
}
void PickerHistory::Confirm(const wstring& key, const Reading& selection) {
    // A selector may continue exposing its old label for one frame after
    // selection. Use the confirmed click time if a turn started in that gap.
    while (!samples.empty() && samples.back().At >= selection.At) samples.pop_back();
    Add(selection);
    auto saved = frozen.find(key);
    if (saved != frozen.end() && saved->second.At > selection.At && saved->second.At - selection.At <= 1500)
        saved->second.Choice = selection.Choice;
}
ModelChoice PickerHistory::Before(const wstring& key, int64_t started, bool firstTurn) {
    if (started <= 0) return {};
    const auto previous = frozen.find(key);
    if (previous != frozen.end() && previous->second.At == started) return previous->second.Choice;
    for (auto it = samples.rbegin(); it != samples.rend(); ++it) {
        if (it->At >= started) continue;
        if (started - it->At > 3000 || (!firstTurn && it->At <= lastDraftSample)) break;
        if (frozen.size() >= 256 && previous == frozen.end()) {
            frozen.erase(std::min_element(frozen.begin(), frozen.end(), [](const auto& a, const auto& b) {
                return a.second.At < b.second.At;
            }));
        }
        frozen[key] = {started, it->Choice};
        return it->Choice;
    }
    return {};
}

namespace {
[[noreturn]] void guardError(DWORD code) {
    throw std::system_error(static_cast<int>(code), std::system_category(), "Pulse model preference");
}
}

void RouteGuard::Load(const wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return;
        guardError(code);
    }
    // Version 2.x stores three short ASCII lines in UTF-8, sometimes with a BOM.
    char buffer[512];
    DWORD count = 0;
    const auto ok = ReadFile(file, buffer, sizeof buffer, &count, nullptr);
    const auto code = GetLastError();
    CloseHandle(file);
    if (!ok) guardError(code);
    if (count == sizeof buffer) return;
    std::string_view rest(buffer, count);
    if (rest.substr(0, 3) == "\xEF\xBB\xBF") rest.remove_prefix(3);
    std::string_view lines[3];
    for (auto& line : lines) {
        if (rest.empty()) return;
        auto n = rest.find_first_of("\r\n");
        line = rest.substr(0, n);
        if (n == std::string_view::npos) rest = {};
        else rest.remove_prefix(n + (rest.substr(n, 2) == "\r\n" ? 2 : 1));
    }
    if (!rest.empty()) return;
    int64_t at{};
    auto end = lines[2].data() + lines[2].size();
    const auto parsed = std::from_chars(lines[2].data(), end, at);
    if (parsed.ec != std::errc{} || parsed.ptr != end || at < 1) return;
    ModelChoice value(wstring(lines[0].begin(), lines[0].end()), wstring(lines[1].begin(), lines[1].end()));
    if (value.Model.empty()) return;
    Choice = std::move(value);
    Since = at;
}
void RouteGuard::Save(const wstring& path, const ModelChoice& choice, int64_t now) {
    // Never pin a request-only strength as a preset. Keep the previous file
    // and in-memory choice intact if writing or replacing the new one fails.
    ModelChoice value(choice.Model, choice.Mode == RunMode::Unknown ? L"" : choice.Selection());
    if (value.Model.empty()) {
        if (!DeleteFileW(path.c_str())) {
            const auto code = GetLastError();
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) guardError(code);
        }
        value = {};
    } else {
        if (now <= 0) guardError(ERROR_INVALID_DATA);
        const auto parent = std::filesystem::path(path).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent);
        const auto text = value.Model + L"\r\n" + value.Selection() + L"\r\n" + std::to_wstring(now) + L"\r\n";
        std::string bytes;
        bytes.reserve(text.size());
        for (const wchar_t c : text) bytes.push_back(static_cast<char>(c));
        const auto temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                          std::to_wstring(GetTickCount64()) + L".tmp";
        const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) guardError(GetLastError());
        DWORD written = 0;
        DWORD code = ERROR_SUCCESS;
        if (!WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)) code = GetLastError();
        else if (written != bytes.size()) code = ERROR_WRITE_FAULT;
        if (!CloseHandle(file) && !code) code = GetLastError();
        if (!code && !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) code = GetLastError();
        if (code) {
            DeleteFileW(temp.c_str());
            guardError(code);
        }
    }
    Choice = std::move(value);
    Since = Choice.Model.empty() ? 0 : now;
}

} // namespace pulse
