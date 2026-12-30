#pragma once
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pulse {

// The scan thread records visits. The UI may pin a conversation at any time.
// A pin is scoped both to its desktop window and to the originating route.
class ConversationPool {
public:
    void Visit(const std::wstring& thread);
    std::vector<std::wstring> Visited() const;
    void Pin(const std::optional<std::wstring>& route, const std::wstring& selected);
    std::wstring Selection(const std::optional<std::wstring>& route) const;
private:
    mutable std::mutex lock_;
    std::vector<std::wstring> visits_;
    std::unordered_map<std::wstring, std::wstring> pins_;
};

// One tracker per host process. Only the scan thread mutates the tracker.
// A shared pool remains valid if the host closes during a panel update.
class DesktopRoutes {
public:
    inline static constexpr wchar_t PackageFamily[] = L"OpenAI.Codex_2p2nqsd0c76g0";
    explicit DesktopRoutes(const std::optional<std::wstring>& directory = std::nullopt,
                           const std::wstring& local = L"");
    // nullopt = standalone, empty = desktop with no verified thread.
    std::optional<std::wstring> Read(DWORD processId, HWND hwnd,
        const std::function<bool()>& canBind = {});
    bool InSettings(HWND hwnd) const;
    bool InDraft(HWND hwnd) const;
    std::shared_ptr<ConversationPool> Pool(HWND hwnd) const;
    void ForgetClosed(const std::function<bool(HWND)>& isOpen);
private:
    struct Window {
        std::wstring thread;
        bool settings = false, draft = false;
        std::shared_ptr<ConversationPool> pool = std::make_shared<ConversationPool>();
    };
    struct Cursor {
        std::uint64_t identity = 0, offset = 0;
        bool skipping = false;
    };
    std::vector<std::wstring> roots_;
    std::vector<std::vector<std::wstring>> groups_;
    std::unordered_map<std::wstring, Cursor> cursors_;
    std::unordered_map<HWND, int> bindings_;
    std::unordered_map<int, Window> windows_;
    DWORD pid_ = 0;
    int focused_ = 0, lastNav_ = 0;
    bool deferred_ = false;
    std::uint64_t discover_ = 0, launched_ = 0;
    std::vector<char> buffer_;
    const Window* Lookup(HWND hwnd) const;
    void Reset(DWORD pid);
    void Discover();
    bool Tail(const std::wstring& path);
    void Observe(std::string_view line);
};

// Enabled returns false for absent/disabled entries. Access errors and
// entries owned by another program throw std::runtime_error (UTF-8).
struct CodexStartup {
    static bool Enabled();
    static void Configure(bool enable);
};
struct LoginStartup {
    static bool Enabled();
    static void Configure(bool enable);
};

} // namespace pulse
