#pragma once
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace pulse {

enum class RunMode { Unknown, Standard, Ultra, Persistent };

// An observed request strength can be known even when the picker mode is not.
struct ModelChoice {
    std::wstring Model, Effort;
    RunMode Mode = RunMode::Unknown;
    bool PersistentAlias = false;

    ModelChoice() = default;
    ModelChoice(std::wstring_view model, std::wstring_view setting);
    static const ModelChoice Empty;
    static ModelChoice FromRequest(std::wstring_view model, std::wstring_view effort);
    static ModelChoice ParsePicker(std::wstring_view label);
    std::wstring Selection() const;
    bool Known() const;
    bool Same(const ModelChoice& other) const;
    bool ModelDiffers(const ModelChoice& other) const;
    bool ModeDiffers(const ModelChoice& other) const;
    bool EffortDiffers(const ModelChoice& other) const;
    bool Differs(const ModelChoice& other) const;
    ModelChoice WithFallback(const ModelChoice& fallback) const;
private:
    ModelChoice(std::wstring_view model, std::wstring_view setting, bool request);
};

// Only the first transition is retained, even if the backend switches back.
struct FingerprintChange {
    std::wstring Model, From, To;
    int64_t At = 0;
};

struct TurnRoute {
    std::wstring Id, Root;
    int64_t Started = 0, LastReplyAt = 0, RedirectAt = 0;
    std::wstring Fingerprint;
    bool Compared = false;
    std::optional<FingerprintChange> Change;
    ModelChoice Applied, Context, Update, Reply;
    ModelChoice FirstReply, OtherReply, Prior, From, To;
    bool Redirected = false;
    int Responses = 0, Unlabelled = 0;
    ModelChoice Config() const;
    void Configure(const ModelChoice& value, bool context);
    void Response(std::wstring_view model, int64_t at);
};

struct RouteCheck {
    TurnRoute Turn;
    ModelChoice Target, ModelDifference, ModeDifference, EffortDifference;

    RouteCheck() = default;
    RouteCheck(TurnRoute turn, const ModelChoice& expected);
    bool Alert() const;
    bool HasDifference() const;
    int Priority() const;
    int64_t NoticeTime(int64_t fallback) const;
    bool Verified() const;
    std::wstring Status() const;
};

struct AgentDispatch {
    std::wstring Id, Path, ParentTurn, End;
    int64_t Start = 0, Finished = 0, FirstEnd = 0;
    ModelChoice Expected;
};

struct AgentRoute {
    std::wstring Id, Path, State, FilePath;
    bool Current = false, Running = false, Resumed = false;
    int64_t At = 0;
    int Depth = 0;
    ModelChoice Dispatch;
    RouteCheck Check;

    bool Pending() const;
    std::wstring Name() const;
};

// Each host window owns an independent picker history.
class PickerHistory {
public:
    struct Reading { int64_t At = 0; ModelChoice Choice; };
    void Reset();
    void Navigate(bool fromDraft);
    void Add(Reading sample);
    void Confirm(const std::wstring& key,const Reading& selection);
    ModelChoice Before(const std::wstring& key, int64_t started, bool firstTurn = false);
private:
    std::deque<Reading> samples;
    std::unordered_map<std::wstring, Reading> frozen;
    int64_t lastDraftSample = 0;
};

struct RouteGuard {
    ModelChoice Choice;
    int64_t Since = 0;
    void Load(const std::wstring& path);
    void Save(const std::wstring& path, const ModelChoice& choice, int64_t now);
};

} // namespace pulse
