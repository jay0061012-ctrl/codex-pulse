#include "desktop.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <sddl.h>
#include <taskschd.h>
#include <wrl/client.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace pulse {
namespace {

struct HandleCloser {
    void operator()(HANDLE h) const { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
struct FindCloser {
    void operator()(HANDLE h) const { if (h != INVALID_HANDLE_VALUE) FindClose(h); }
};
using Handle = std::unique_ptr<void, HandleCloser>;
using Search = std::unique_ptr<void, FindCloser>;

std::wstring localDirectory() {
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), size);
    if (!n || n >= size) return {};
    value.resize(n);
    return value;
}

std::wstring joinPath(const std::wstring& root, const wchar_t* name) {
    return root + (root.empty() || root.back() == L'\\' || root.back() == L'/' ? L"" : L"\\") + name;
}

std::uint64_t fileTime(FILETIME time) {
    return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool begins(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

// Desktop navigation fields and thread UUIDs are ASCII even in UTF-8 logs.
// Parse the fields in place. Never retain a line, query string or fragment.
std::string_view field(std::string_view line, std::string_view marker) {
    auto pos = line.find(marker);
    if (pos == std::string_view::npos) return {};
    auto value = line.substr(pos + marker.size());
    return value.substr(0, value.find_first_of(" \r"));
}

int windowNumber(std::string_view token) {
    if (token.empty()) return 0;
    int id = 0;
    auto result = std::from_chars(token.data(), token.data() + token.size(), id);
    return result.ec == std::errc{} && result.ptr == token.data() + token.size() && id > 0 ? id : 0;
}

std::wstring threadId(std::string_view page) {
    if (!begins(page, "/local/")) return {};
    auto rest = page.substr(7);
    auto raw = rest.substr(0, rest.find('/'));
    if (raw.size() != 36) return {};
    std::wstring id;
    id.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return {};
        } else if (c >= 'A' && c <= 'F') {
            c += 'a' - 'A';
        } else if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) {
            return {};
        }
        id.push_back(static_cast<wchar_t>(c));
    }
    return id;
}

} // namespace

void ConversationPool::Visit(const std::wstring& thread) {
    if (thread.empty()) return;
    std::lock_guard<std::mutex> guard(lock_);
    auto found = std::find(visits_.begin(), visits_.end(), thread);
    if (found == visits_.end()) visits_.insert(visits_.begin(), thread);
    else if (found != visits_.begin()) std::rotate(visits_.begin(), found, found + 1);
}

std::vector<std::wstring> ConversationPool::Visited() const {
    std::lock_guard<std::mutex> guard(lock_);
    return visits_;
}

void ConversationPool::Pin(const std::optional<std::wstring>& route, const std::wstring& selected) {
    if (route && route->empty()) return;
    std::lock_guard<std::mutex> guard(lock_);
    const auto key = route.value_or(L"standalone");
    if (selected.empty()) pins_.erase(key);
    else if (!route || std::find(visits_.begin(), visits_.end(), selected) != visits_.end())
        pins_[key] = selected;
}

std::wstring ConversationPool::Selection(const std::optional<std::wstring>& route) const {
    std::lock_guard<std::mutex> guard(lock_);
    auto pin = pins_.find(route.value_or(L"standalone"));
    return pin == pins_.end() ? std::wstring{} : pin->second;
}

DesktopRoutes::DesktopRoutes(const std::optional<std::wstring>& directory, const std::wstring& local) {
    if (directory) {
        if (!directory->empty()) roots_.push_back(*directory);
        return;
    }
    const auto root = local.empty() ? localDirectory() : local;
    if (root.empty()) return;
    roots_.push_back(joinPath(root, L"Packages\\") + PackageFamily + L"\\LocalCache\\Local\\Codex\\Logs");
    roots_.push_back(joinPath(root, L"Codex\\Logs"));
}

void DesktopRoutes::Reset(DWORD pid) {
    pid_ = pid;
    deferred_ = false;
    focused_ = lastNav_ = 0;
    discover_ = launched_ = 0;
    windows_.clear();
    bindings_.clear();
    groups_.clear();
    cursors_.clear();
    if (!pid) return;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    FILETIME start{}, end{}, kernel{}, user{};
    if (process && GetProcessTimes(process.get(), &start, &end, &kernel, &user)) {
        // Compare native FILETIMEs. Allow for log timestamp rounding at launch.
        constexpr std::uint64_t allowance = 3 * 10000000;
        if (fileTime(start) > allowance) launched_ = fileTime(start) - allowance;
    }
}

void DesktopRoutes::Observe(std::string_view line) {
    if (line.find("received browser sidebar owner sync ") != std::string_view::npos) {
        auto id = windowNumber(field(line, " windowId="));
        auto route = field(line, " ownerRoutePath=");
        if (!id || route.empty()) return;
        auto page = route.substr(0, route.find_first_of("?#"));
        auto& owner = windows_[id];
        owner.settings = page == "/settings" || begins(page, "/settings/");
        owner.draft = page == "/" || begins(page, "/local/client-new-thread:");
        owner.thread = threadId(page);
        owner.pool->Visit(owner.thread);
        lastNav_ = id;
    } else if (field(line, " rendererWindowFocused=") == "true") {
        if (auto id = windowNumber(field(line, " rendererWindowId="))) focused_ = id;
    }
}

void DesktopRoutes::Discover() {
    discover_ = GetTickCount64() + 4000;
    groups_.clear();
    const auto pidMarker = L"-" + std::to_wstring(pid_) + L"-t0-";
    for (const auto& root : roots_) {
        // Do not follow linked subdirectories outside a desktop log root.
        // Retain only the four newest files, ordered oldest to newest.
        std::vector<std::wstring> dirs{root};
        std::vector<std::pair<std::uint64_t, std::wstring>> files;
        while (!dirs.empty()) {
            auto dir = std::move(dirs.back());
            dirs.pop_back();
            WIN32_FIND_DATAW entry{};
            Search search(FindFirstFileExW(joinPath(dir, L"*").c_str(), FindExInfoBasic,
                &entry, FindExSearchNameMatch, nullptr, 0));
            if (search.get() == INVALID_HANDLE_VALUE) continue;
            do {
                if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                auto name = entry.cFileName;
                if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (wcscmp(name, L".") && wcscmp(name, L".."))
                        dirs.push_back(joinPath(dir, name));
                    continue;
                }
                auto created = fileTime(entry.ftCreationTime);
                if (created < launched_ || _wcsnicmp(name, L"codex-desktop-", 14) != 0) continue;
                auto length = wcslen(name);
                if (length < 18 || _wcsicmp(name + length - 4, L".log") != 0) continue;
                const auto end = name + length - 4;
                if (std::search(name + 14, end, pidMarker.begin(), pidMarker.end(),
                    [](wchar_t a, wchar_t b) { return a == b || (a == L'T' && b == L't'); }) == end)
                    continue;
                files.emplace_back(created, joinPath(dir, name));
                std::sort(files.begin(), files.end());
                if (files.size() > 4) files.erase(files.begin());
            } while (FindNextFileW(search.get(), &entry));
        }
        if (!files.empty()) {
            auto& paths = groups_.emplace_back();
            for (auto& f : files) paths.push_back(std::move(f.second));
        }
    }
    for (auto it = cursors_.begin(); it != cursors_.end();) {
        const bool active = std::any_of(groups_.begin(), groups_.end(), [&](const auto& group) {
            return std::find(group.begin(), group.end(), it->first) != group.end();
        });
        if (active) ++it;
        else it = cursors_.erase(it);
    }
}

bool DesktopRoutes::Tail(const std::wstring& path) {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) return false;
    // An open writer's directory entry may still report an older size.
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info)) return false;
    const auto end = (std::uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    const auto identity = (std::uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    auto& cursor = cursors_[path];
    if (cursor.identity != identity || cursor.offset > end) cursor = {identity, 0, false};
    if (cursor.offset == end) return true;
    constexpr std::uint64_t maxBytes = 4u * 1024 * 1024;
    if (end - cursor.offset > maxBytes) {
        cursor.offset = end - maxBytes;
        cursor.skipping = true;
    }
    if (buffer_.empty()) buffer_.resize(65536);
    while (cursor.offset < end) {
        LARGE_INTEGER seek{};
        seek.QuadPart = static_cast<LONGLONG>(cursor.offset);
        if (!SetFilePointerEx(file.get(), seek, nullptr, FILE_BEGIN)) return false;
        const DWORD wanted = static_cast<DWORD>(std::min<std::uint64_t>(end - cursor.offset, buffer_.size()));
        DWORD count = 0;
        if (!ReadFile(file.get(), buffer_.data(), wanted, &count, nullptr)) return false;
        const char* first = buffer_.data();
        const char* last = first + count;
        while (auto nl = static_cast<const char*>(std::memchr(first, '\n', last - first))) {
            if (!cursor.skipping && nl != first)
                Observe(std::string_view(first, static_cast<size_t>(nl - first)));
            cursor.skipping = false;
            first = nl + 1;
        }
        if (first == buffer_.data()) {
            if (count < buffer_.size()) break;  // Wait for the rest of this line on the next poll.
            cursor.skipping = true;             // Ignore the rest of an oversized log record.
            cursor.offset += count;
        } else {
            cursor.offset += first - buffer_.data();
        }
    }
    return true;
}

std::optional<std::wstring> DesktopRoutes::Read(DWORD processId, HWND hwnd,
    const std::function<bool()>& canBind) {
    if (pid_ != processId) Reset(processId);
    if (!processId || !hwnd) return std::nullopt;
    if (!deferred_) focused_ = lastNav_ = 0;
    if (GetTickCount64() >= discover_) Discover();
    bool readable = false;
    // Prefer a readable packaged source. A classic location may alias it or contain stale routes.
    for (const auto& group : groups_) {
        for (const auto& path : group) if (Tail(path)) readable = true;
        if (!readable) continue;
        // Recover the primary route after a transient lock, even when its
        // log has no new navigation. A cursor is valid only for the source
        // whose events most recently supplied the window states.
        for (const auto& other : groups_)
            if (&other != &group)
                for (const auto& path : other) cursors_.erase(path);
        break;
    }
    if (!readable) {
        discover_ = std::min<std::uint64_t>(discover_, GetTickCount64() + 1000);
        return std::wstring{};
    }
    if (const auto* window = Lookup(hwnd)) return window->thread;
    // Preserve the latest focus hint for the next active window when
    // focus switches while the worker is tailing desktop logs.
    deferred_ = canBind && !canBind();
    if (deferred_) return std::wstring{};

    // Electron window IDs and HWNDs are different identifiers. Never remap a
    // known HWND in response to another renderer's delayed focus message.
    int owner = 0, count = 0;
    for (const auto& item : windows_) {
        const auto id = item.first;
        if (std::any_of(bindings_.begin(), bindings_.end(), [id](const auto& pair) {
            return pair.second == id;
        })) continue;
        ++count;
        if (id == focused_) { owner = id; break; }
        if (id == lastNav_ || count == 1) owner = id;
        else if (owner != lastNav_) owner = 0;
    }
    if (!owner) return std::wstring{};
    bindings_.emplace(hwnd, owner);
    return windows_.at(owner).thread;
}

const DesktopRoutes::Window* DesktopRoutes::Lookup(HWND hwnd) const {
    auto binding = bindings_.find(hwnd);
    if (binding == bindings_.end()) return nullptr;
    auto state = windows_.find(binding->second);
    return state == windows_.end() ? nullptr : &state->second;
}

bool DesktopRoutes::InSettings(HWND hwnd) const {
    auto state = Lookup(hwnd);
    return state && state->settings;
}

bool DesktopRoutes::InDraft(HWND hwnd) const {
    auto state = Lookup(hwnd);
    return state && state->draft;
}

std::shared_ptr<ConversationPool> DesktopRoutes::Pool(HWND hwnd) const {
    auto state = Lookup(hwnd);
    return state ? state->pool : nullptr;
}

void DesktopRoutes::ForgetClosed(const std::function<bool(HWND)>& isOpen) {
    for (auto it = bindings_.begin(); it != bindings_.end();) {
        if (isOpen(it->first)) ++it;
        else {
            windows_.erase(it->second);
            it = bindings_.erase(it);
        }
    }
}

namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t taskName[] = L"Codex Pulse - Start with Codex";
constexpr wchar_t author[] = L"Codex Pulse";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runName[] = L"CodexPulse";

void check(HRESULT result) {
    if (FAILED(result)) {
        char code[16]{};
        std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(result));
        throw std::runtime_error(std::string("Windows 启动设置操作失败，错误码 ") + code);
    }
}

std::wstring executable() {
    std::wstring path(512, L'\0');
    for (;;) {
        DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (!length) throw std::runtime_error("无法读取当前程序路径。");
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        if (path.size() >= 32768) throw std::runtime_error("当前程序路径过长。");
        path.resize(path.size() * 2);
    }
}

bool samePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
        b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool fileExists(const std::wstring& path) {
    auto attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring userSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        throw std::runtime_error("无法读取当前用户信息。");
    Handle owned(token);
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> storage(size);
    if (!size || !GetTokenInformation(token, TokenUser, storage.data(), size, &size))
        throw std::runtime_error("无法读取当前用户标识。");
    LPWSTR text = nullptr;
    auto user = reinterpret_cast<const TOKEN_USER*>(storage.data());
    if (!ConvertSidToStringSidW(user->User.Sid, &text))
        throw std::runtime_error("无法解析当前用户标识。");
    std::unique_ptr<wchar_t, decltype(&LocalFree)> freeText(text, &LocalFree);
    return text;
}

// The caller can already have initialized COM in either apartment.
struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Apartment() { if (result != RPC_E_CHANGED_MODE) check(result); }
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct Text {
    BSTR value = nullptr;
    Text() = default;
    explicit Text(const wchar_t* s) : value(SysAllocString(s)) {
        if (!value) throw std::bad_alloc();
    }
    explicit Text(const std::wstring& s) : Text(s.c_str()) {}
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
    ~Text() { SysFreeString(value); }
    operator BSTR() const { return value; }
    std::wstring str() const { return value ? std::wstring(value, SysStringLen(value)) : L""; }
};

void addEvent(ITaskDefinition* definition, const std::wstring& channel, const std::wstring& filter) {
    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger> trigger;
    ComPtr<IEventTrigger> event;
    check(definition->get_Triggers(&triggers));
    check(triggers->Create(TASK_TRIGGER_EVENT, &trigger));
    check(trigger.As(&event));
    check(event->put_Subscription(Text(L"<QueryList><Query Id='0' Path='" + channel
        + L"'><Select Path='" + channel + L"'>" + filter + L"</Select></Query></QueryList>")));
    check(event->put_Enabled(VARIANT_TRUE));
}

struct Schedule {
    Apartment com;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    ComPtr<IRegisteredTask> task;
    ComPtr<ITaskDefinition> definition;
    std::wstring existingPath;

    Schedule() {
        check(CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(&service)));
        VARIANT empty{};
        check(service->Connect(empty, empty, empty, empty));
        check(service->GetFolder(Text(L"\\"), &folder));
        HRESULT hr = folder->GetTask(Text(taskName), &task);
        if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) return;
        check(hr);

        // The task name alone is not evidence of ownership. Inspect all actions
        // before allowing either a replacement or removal.
        check(task->get_Definition(&definition));
        ComPtr<IRegistrationInfo> info;
        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> launch;
        Text creator, program, args;
        long count = 0;
        check(definition->get_RegistrationInfo(&info));
        check(info->get_Author(&creator.value));
        check(definition->get_Actions(&actions));
        check(actions->get_Count(&count));
        constexpr auto conflict = "同名计划任务已由其他程序使用。";
        if (creator.str() != author || count != 1) throw std::runtime_error(conflict);
        check(actions->get_Item(1, &action));
        if (FAILED(action.As(&launch))) throw std::runtime_error(conflict);
        check(launch->get_Path(&program.value));
        check(launch->get_Arguments(&args.value));
        existingPath = program.str();
        const auto local = localDirectory();
        const auto canonical = joinPath(local, L"Programs\\Codex Pulse\\Codex Pulse.exe");
        if ((!samePath(existingPath, executable()) && (local.empty() || !samePath(existingPath, canonical))) ||
            (args.str() != L"--tray" && args.str() != L"--with-codex"))
            throw std::runtime_error(conflict);
    }

    bool enabled() const {
        if (!task || !fileExists(existingPath)) return false;
        VARIANT_BOOL on = VARIANT_FALSE;
        check(task->get_Enabled(&on));
        if (!on) return false;
        ComPtr<ITriggerCollection> triggers;
        long count = 0;
        check(definition->get_Triggers(&triggers));
        check(triggers->get_Count(&count));
        if (!count) return false;
        ComPtr<ITrigger> trigger;
        ComPtr<IEventTrigger> event;
        check(triggers->get_Item(1, &trigger));
        check(trigger->get_Enabled(&on));
        if (!on || FAILED(trigger.As(&event))) return false;
        Text query;
        check(event->get_Subscription(&query.value));
        return query.str().find(std::wstring(DesktopRoutes::PackageFamily) + L"!App") != std::wstring::npos;
    }

    void configure(bool enable) {
        if (!enable) {
            if (task) check(folder->DeleteTask(Text(taskName), 0));
            return;
        }

        // Target the package's stable application ID, never a versioned path.
        const auto app = std::wstring(DesktopRoutes::PackageFamily) + L"!App";
        const auto sid = userSid();
        const auto path = task && fileExists(existingPath) ? existingPath : executable();
        ComPtr<ITaskDefinition> next;
        ComPtr<IRegistrationInfo> info;
        ComPtr<IPrincipal> principal;
        ComPtr<ITaskSettings> settings;
        check(service->NewTask(0, &next));
        check(next->get_RegistrationInfo(&info));
        check(info->put_Author(Text(author)));
        check(info->put_Description(Text(L"打开 Windows 版 Codex 时，在本用户会话启动 Codex Pulse 用量仪表盘。可在仪表盘设置中解除绑定。")));
        check(next->get_Principal(&principal));
        Text principalSid(sid);
        check(principal->put_UserId(principalSid));
        check(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN));
        check(principal->put_RunLevel(TASK_RUNLEVEL_LUA));
        check(next->get_Settings(&settings));
        check(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE));
        check(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE));
        check(settings->put_ExecutionTimeLimit(Text(L"PT0S")));
        check(settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW));
        check(settings->put_Enabled(VARIANT_TRUE));
        check(settings->put_AllowDemandStart(VARIANT_TRUE));

        addEvent(next.Get(), L"Microsoft-Windows-AppModel-Runtime/Admin",
            L"*[System[EventID=201] and EventData[Data[@Name='ApplicationName']='" + app + L"']]");
        addEvent(next.Get(), L"Microsoft-Windows-TWinUI/Operational",
            L"*[System[EventID=1621 and Security[@UserID='" + sid +
            L"']] and EventData[Data[@Name='ApplicationId']='" + app + L"' and Data[@Name='Result']='0']]");

        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> launch;
        check(next->get_Actions(&actions));
        check(actions->Create(TASK_ACTION_EXEC, &action));
        check(action.As(&launch));
        check(launch->put_Path(Text(path)));
        check(launch->put_Arguments(Text(L"--with-codex")));
        check(launch->put_WorkingDirectory(Text(path.substr(0, path.find_last_of(L"\\/")))));

        VARIANT account{}, empty{};
        account.vt = VT_BSTR;
        account.bstrVal = principalSid; // Borrowed for this synchronous call.
        ComPtr<IRegisteredTask> registered;
        check(folder->RegisterTaskDefinition(Text(taskName), next.Get(), task ? TASK_UPDATE : TASK_CREATE,
            account, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, &registered));
    }
};

bool loginEntry(const std::wstring& path) {
    DWORD bytes = 0;
    auto read = [&](void* value) {
        return RegGetValueW(HKEY_CURRENT_USER, runKey, runName,
            RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, value, &bytes);
    };
    auto result = read(nullptr);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) return false;
    check(HRESULT_FROM_WIN32(result));
    if (bytes > 65536 || bytes < sizeof(wchar_t) || bytes % sizeof(wchar_t))
        throw std::runtime_error("登录启动项格式异常。");
    std::wstring command(bytes / sizeof(wchar_t), L'\0');
    result = read(command.data());
    check(HRESULT_FROM_WIN32(result));
    if (bytes < sizeof(wchar_t)) throw std::runtime_error("登录启动项格式异常。");
    command.resize(bytes / sizeof(wchar_t) - 1);
    if (samePath(command, L"\"" + path + L"\" --background")) return true;
    throw std::runtime_error("同名登录启动项已由其他程序使用。");
}

} // namespace

bool CodexStartup::Enabled() {
    return Schedule{}.enabled();
}

void CodexStartup::Configure(bool enable) {
    Schedule{}.configure(enable);
    if (enable && !Enabled()) throw std::runtime_error("未能验证 Codex 启动任务。");
}

bool LoginStartup::Enabled() {
    return loginEntry(executable());
}

void LoginStartup::Configure(bool enable) {
    const auto path = executable();
    if (loginEntry(path) == enable) return;
    if (enable) {
        auto value = L"\"" + path + L"\" --background";
        auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        check(HRESULT_FROM_WIN32(RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runName, REG_SZ, value.c_str(), bytes)));
    } else {
        check(HRESULT_FROM_WIN32(RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runName)));
    }
}

} // namespace pulse
