#pragma once

#include "routing.hpp"
#include <array>
#include <variant>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pulse {

int LocalDate(int64_t unixSeconds);
int64_t LocalMidnight(int date);
int ShiftDate(int date, int days);

// Rollout times are Unix milliseconds. Quota resets and weekly readings
// are in seconds, and calendar keys use local YYYYMMDD (independent of DST).
struct Tokens {
    int64_t Input{}, Cached{}, Output{}, Reason{};
    int64_t Total() const { return Input + Output; }
    int64_t Uncached() const { return Input - Cached; }
    double Hit() const { return Input > 0 ? 100.0 * Cached / Input : -1; }
    void Add(const Tokens& t);
};

enum UsagePeriod { UsageToday, UsageMonth, UsageAll, UsagePeriods };
struct UsageTotal {
    Tokens Sum;
    int64_t Requests{};
    void Add(const Tokens& tokens, int64_t requests = 1) {
        Sum.Add(tokens);
        Requests += requests;
    }
};

// Only this conversation's counters cross to the side card. No account
// rollups, agent graph, transcript, history or dashboard pin is involved.
struct SideUsage {
    std::wstring Id;
    Tokens Sum, Last;
    int64_t Requests{}, Context{}, Window{};
};
using UsageTotals = std::array<UsageTotal, UsagePeriods>;
struct Workspace {
    std::wstring Path;
    bool Current{};
    UsageTotals Usage{};
};

// Store common response keys inline. Any unrecognized format, case or
// code unit remains verbatim. Hash collisions still compare full keys.
class ResponseKey {
    using Packed = std::array<unsigned char,31>;
    std::variant<std::wstring,Packed> value;
public:
    ResponseKey() = default;
    ResponseKey(const std::wstring& id);
    ResponseKey(const wchar_t* id) : ResponseKey(std::wstring(id)) {}
    bool operator==(const ResponseKey& other) const { return value == other.value; }
    bool operator!=(const ResponseKey& other) const { return !(*this == other); }
    size_t hash() const noexcept;
};

struct Sample {
    int64_t At{};
    ResponseKey Id;
    Tokens T;
    double Seconds{};
    bool Wait{};
    double Speed() const { return Seconds > 0 ? T.Output / Seconds : 0; }
};

struct WindowLimit {
    int64_t Minutes{}, Reset{};
    double Remaining{};
};

struct Limits {
    int64_t At{};
    std::wstring Plan;
    std::vector<WindowLimit> Values;
};

struct Reading {
    int64_t At{}, Reset{};
    double Used{};
};

using TrendDays = std::map<int, std::vector<double>>;

// One value per local date across all resets. -1 denotes no measurement.
struct QuotaPeriod {
    std::array<int,7> Dates{};
    std::array<double,7> Values{};
    int Count{};
    double Mean{-1};
    bool Split{};
    QuotaPeriod(const TrendDays& days, int today, bool previous = false);
};

struct Week {
    int Marker{};
    int64_t Reset{}, Exhaust{}, Span{};
    double Rate{-1}, Used{}; // Rate is projected over 24h for ETA only.
    bool Stale{};
    static int RemainingPercent(int64_t seconds);
    static int FirstDay(int date, bool previousWeek);
    static TrendDays Trend(const std::vector<Reading>& history, int64_t now);
    static std::optional<Week> Build(const std::vector<Reading>& history,
                                     const WindowLimit& quota, int64_t now);
};

struct Log {
    std::wstring FilePath, Id, Account, Model, Title, Effort, Directory;
    bool KnownAccount() const { return !Account.empty() && Account.front() != L'?'; }
    bool Archived{}, Child{}, Cli{}, Running{};
    int64_t Offset{}, At{}, Context{}, Window{}, Started{}, Elapsed{}, FinishedOutput{};
    int Commands{}, Mcp{}, Other{}, Replies{}, Users{}, Thinking{}, Turns{}, Completed{}, Errors{};
    int Tools() const { return Commands + Mcp + Other; }
    int Steps() const { return Tools() + Replies + Users + Thinking; }
    std::vector<Sample> Samples;
    std::vector<int64_t> Ttft;
    std::optional<Limits> Quota;
    int Compressions{};
    std::vector<Reading> Weekly;
    Tokens Sum, Last;
    double GenSeconds{}, GenOutput{};
    std::wstring Label() const;

    std::wstring ParentId, AgentPath, EndState, ForkedFrom;
    TurnRoute Route;
    std::shared_ptr<const TurnRoute> PreviousIssue;
    std::shared_ptr<const FingerprintChange> PreviousChange;
    std::wstring LastFingerprint, FingerprintModel;
    std::unordered_map<std::wstring, AgentDispatch> Dispatches;
    ModelChoice PendingSettings;
    int64_t HistoryLines{}, LineNumber{};
    bool Belongs(const std::wstring& turn) const;
    void BeginRoute(const std::wstring& turnId, const std::wstring& rootId, int64_t at);
    void RecordResponse(const std::wstring& model, const std::wstring& threadId,
                        const std::wstring& turnId, const std::wstring& responseId,
                        const std::wstring& stamp, int64_t at);
    void ApplySettings(const std::wstring& threadId, const ModelChoice& choice);
    void Activity(const std::wstring& threadId, const std::wstring& turnId,
                  const std::wstring& agentId, const std::wstring& kind,
                  const std::wstring& path, const ModelChoice& expected, int64_t at);
    void Identify(const std::wstring& model);
    void Line(std::string_view utf8);
    void Line(std::wstring_view wide);
    std::shared_ptr<Log> Snapshot() const;

private:
    int64_t boundary{}, modelStart{}, turnOutput{}, lastCumulative{}, lastEvent{}, startedWindow{}, countAt{};
    bool records{}, inheritedFork{};
    // The response string is stored once in Samples. Always compare IDs on
    // a hash collision, including collisions across conversations.
    std::vector<size_t> seen;
    void Add(const Tokens& t, ResponseKey id, int64_t at, bool current = true);
    bool Seen(const ResponseKey& id) const;
};

struct Choice {
    std::wstring Title, Id, Model;
    int64_t At{};
    Tokens Sum;
    int Completed{};
    std::wstring Label() const;
};

struct View {
    std::shared_ptr<Log> Current;
    std::optional<Limits> Quota;
    std::optional<Week> Forecast;
    TrendDays QuotaTrend;
    int Errors{}, Files{};
    Tokens Today, Month;
    UsageTotals Account{};
    std::vector<Workspace> Workspaces;
    std::vector<const Workspace*> RankedWorkspaces(UsagePeriod period) const;
    std::map<int, Tokens> Days;
    std::vector<Choice> Choices;
    bool Manual{}, Desktop{}, ManualEffort{};
    std::wstring Scope() const;
    int Date{};
    std::vector<AgentRoute> Agents;
    ModelChoice Picker, Before, Guard;
    bool PreferenceDiffers() const;
    RouteCheck MainRoute() const;
    bool Alert() const;
    bool FingerprintChanged() const;
    std::optional<RouteCheck> PrimaryIssue(const AgentRoute*& agent) const;
    void CollectAgents(const Log& root, const std::vector<const Log*>& records, int64_t now);
};

class Catalog {
public:
    std::wstring Home;
    int Errors{};
    explicit Catalog(std::wstring home);
    ~Catalog();
    Catalog(const Catalog&) = delete;
    Catalog& operator=(const Catalog&) = delete;
    bool Refresh(std::wstring visibleId = L"", const std::wstring& sideId = L"");
    std::optional<SideUsage> RefreshSide(const std::wstring& owner, const std::wstring& id);
    std::optional<SideUsage> ReadSide(const std::wstring& owner, const std::wstring& id) const;
    bool RefreshRoute(const View& shown, const std::wstring& route);
    View Read(std::wstring selected, int64_t nowMs,
              std::optional<std::wstring> route = std::nullopt,
              const std::vector<std::wstring>* visited = nullptr);
private:
    struct Storage;
    std::unique_ptr<Storage> storage;
};

} // namespace pulse
