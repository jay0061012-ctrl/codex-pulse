#include "../desktop.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace pulse {
namespace {
namespace fs = std::filesystem;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

// Test data and HWND values are synthetic. Never configure startup, activate
// a window, or read any desktop logs outside this unique test directory.
struct TempLogs {
    fs::path base, root;
    TempLogs() {
        base = fs::canonical(fs::temp_directory_path());
        root = base / (L"pulse-desktop-test-" + std::to_wstring(GetCurrentProcessId())
            + L"-" + std::to_wstring(GetTickCount64()));
        require(fs::create_directory(root), "fresh directory");
    }
    ~TempLogs() {
        std::error_code ec;
        auto resolved = fs::canonical(root, ec);
        if (!ec && resolved == root && resolved.parent_path() == base &&
            resolved.filename().wstring().find(L"pulse-desktop-test-") == 0)
            fs::remove_all(resolved, ec);
    }
};

const std::string a = "11111111-2222-3333-4444-00000000aaaa";
const std::string b = "00000000-1111-2222-3333-bbbbbbbbbbbb";
const std::wstring wa(a.begin(), a.end()), wb(b.begin(), b.end());
const DWORD pid = GetCurrentProcessId();
const HWND first = reinterpret_cast<HWND>(static_cast<UINT_PTR>(501));
const HWND second = reinterpret_cast<HWND>(static_cast<UINT_PTR>(909));

std::string navigation(int window, const std::string& route) {
    return "info [electron-message-handler] IAB_LIFECYCLE received browser sidebar owner sync "
        "conversationId=client-new-thread:placeholder ownerRoutePath=" + route +
        " windowId=" + std::to_string(window) + "\r\n";
}

std::string logName(DWORD process) {
    return "codex-desktop-test-" + std::to_string(process) + "-t0-i1-000000-0.log";
}

void write(const fs::path& file, const std::string& bytes, bool append = false) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    out << bytes;
    out.close();
    require(static_cast<bool>(out), "write fixture");
}

void discovery(const fs::path& local) {
    auto classic = local / "Codex" / "Logs";
    auto packaged = local / "Packages" / DesktopRoutes::PackageFamily / "LocalCache" /
        "Local" / "Codex" / "Logs" / "2026" / "12" / "21";
    auto file = packaged / logName(pid);
    auto read = [&] { return DesktopRoutes(std::nullopt, local.wstring()).Read(pid, first); };
    const auto na = navigation(1, "/local/" + a), nb = navigation(1, "/local/" + b);
    require(read() == L"", "missing logs must wait");
    write(local / "Packages" / "unexpected" / logName(pid), na);
    write(packaged / logName(pid + 1), na);
    write(packaged / ("codex-desktop-only-" + std::to_string(pid) + "-t2-worker.log"), na);
    require(read() == L"", "ignore wrong package, PID and non-main Electron log");

    write(file, na);
    DesktopRoutes primary(std::nullopt, local.wstring());
    require(primary.Read(pid, first) == wa, "packaged desktop logs");
    write(file, nb, true);
    require(primary.Read(pid, first) == wb, "incremental packaged logs");
    require(DesktopRoutes(classic.wstring(), local.wstring()).Read(pid, first) == L"",
            "explicit location isolated");
    write(classic / logName(pid), na);
    DesktopRoutes failover(std::nullopt, local.wstring());
    require(failover.Read(pid, first) == wb, "only use the first readable source");
    HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    require(locked != INVALID_HANDLE_VALUE, "test lock");
    auto fallback = failover.Read(pid, first);
    CloseHandle(locked);
    require(fallback == wa, "fallback to classic when the packaged file is locked");
    require(failover.Read(pid, first) == wb, "recover the primary source even without a new navigation");
    require(DesktopRoutes(classic.wstring()).Read(pid, first) == wa, "explicit classic path");

    HANDLE old = CreateFileW(file.c_str(), FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    require(old != INVALID_HANDLE_VALUE, "fixture timestamp");
    FILETIME epoch{0xD53E8000, 0x019DB1DE}; // 1970-01-01
    bool stamped = SetFileTime(old, &epoch, nullptr, nullptr) != FALSE;
    CloseHandle(old);
    require(stamped && read() == wa, "a previous process with this PID is ignored");
    std::cout << "PASS | MSIX, classic, override, unavailable, locked, process start and PID isolation\n";
}

void windows(const fs::path& local) {
    auto file = local / logName(pid);
    const auto na = navigation(1, "/local/" + a), nb = navigation(1, "/local/" + b);
    write(file, na + nb.substr(0, nb.size() - 2));
    DesktopRoutes routes(local.wstring());
    auto visit = [&](const std::string& data, HWND hwnd) {
        write(file, data, true);
        return routes.Read(pid, hwnd);
    };
    require(!routes.Read(0, first) && !routes.Read(pid, nullptr), "standalone selection");
    require(routes.Read(pid, first) == wa, "ignore unfinished navigation");
    require(visit("\r\n", first) == wb, "resume partial record");
    for (int i = 0; i < 40; ++i)
        require(visit((i % 2) ? nb : na, first) == ((i % 2) ? wb : wa), "navigation replay");
    require(routes.Read(pid, second) == L"" && !routes.Pool(second), "unknown HWND must wait");
    require(visit(navigation(2, "/local/" + a) + "info rendererWindowFocused=true rendererWindowId=2\n",
        second) == wa && routes.Read(pid, first) == wb, "bind second window");
    auto left = routes.Pool(first), right = routes.Pool(second);
    require(left && right && left != right &&
        left->Visited() == std::vector<std::wstring>{wb, wa} &&
        right->Visited() == std::vector<std::wstring>{wa}, "separate window visit histories");
    right->Pin(wa, wb);
    require(right->Selection(wa).empty(), "unvisited session cannot be pinned");
    left->Pin(wb, wa);
    require(left->Selection(wb) == wa && left->Selection(wa).empty(), "pin scope");
    require(visit(na, first) == wa && visit(nb, first) == wb && left->Selection(wb) == wa,
            "restore pin on returning to the originating thread");
    left->Pin(wb, L"");
    require(left->Selection(wb).empty(), "unpin");
    require(visit(navigation(2, "/local/" + b), second) == wb, "same route in two windows");
    right->Pin(wb, wa);
    require(right->Selection(wb) == wa && left->Selection(wb).empty(), "independent pin at same route");
    require(visit(na + "info rendererWindowFocused=true rendererWindowId=1\n", second) == wb &&
            routes.Read(pid, first) == wa, "delayed focus cannot overwrite binding");
    for (const auto& page : {"/settings/account", "/settings/usage?tab=overview", "/settings", "/settings#usage"}) {
        require(visit(navigation(2, page) + "info rendererWindowFocused=true rendererWindowId=2\n",
            second) == L"" && routes.InSettings(second) && !routes.InSettings(first), "local settings gate");
        DesktopRoutes reboot(local.wstring());
        require(reboot.Read(pid, first) == L"" && reboot.InSettings(first), "restart on settings");
    }
    for (const auto& page : {"/", "/?thread=placeholder", "/local/client-new-thread:placeholder"}) {
        require(visit(navigation(2, page), second) == L"" && routes.InDraft(second) &&
            !routes.InDraft(first) && !routes.InSettings(second), "confirmed draft");
    }
    require(visit(navigation(2, "/settings-test"), second) == L"" &&
            !routes.InSettings(second) && !routes.InDraft(second), "unknown page is not settings or draft");
    require(visit(navigation(2, "/local/" + b + "/child?ref=/settings#usage"), second) == wb,
            "strip path suffixes, queries and fragments");
    require(visit(navigation(2, "/local/11111111-2222-3333-4444-00000000AAAA"), second) == wa,
            "normalize thread UUID");
    require(visit(navigation(2, "/local/" + a + "0"), second) == L"",
            "reject malformed UUID");
    visit(navigation(2, "/settings/usage"), second);
    routes.ForgetClosed([](HWND h) { return h == first; });
    require(!routes.Pool(second) && !routes.InSettings(second) && routes.Pool(first) == left,
            "closing one HWND only drops its own state");
    require(visit(navigation(3, "/local/" + a), second) == wa && routes.Pool(second) != right,
            "a reused HWND gets a fresh pool");
    require(!routes.Read(0, first) && !routes.Pool(first), "process reset");
    ConversationPool localPool;
    localPool.Pin(std::nullopt, wb);
    localPool.Pin(L"", wa);
    require(localPool.Selection(std::nullopt) == wb && localPool.Selection(L"").empty(),
            "standalone and unresolved routes are different");
    std::cout << "PASS | partial records, 40 switches, drafts, settings, independent pins and HWND reuse\n";
}

void boundaries(const fs::path& local) {
    auto file = local / logName(pid);
    const auto na = navigation(1, "/local/" + a), nb = navigation(1, "/local/" + b);
    write(file, std::string(65500, 'x') + "\n" + na);
    DesktopRoutes routes(local.wstring());
    require(routes.Read(pid, first) == wa, "record crossing a 64 KiB boundary");
    write(file, std::string(65536, 'x'), true);
    require(routes.Read(pid, first) == wa, "oversized record remains incomplete");
    write(file, nb, true);
    require(routes.Read(pid, first) == wa, "a suffix of a long line is not a navigation");
    write(file, nb);
    require(routes.Read(pid, first) == wb, "truncated log is replayed");
    write(file, na + std::string(4 * 1024 * 1024, 'z') + "\n" + nb);
    DesktopRoutes bounded(local.wstring());
    require(bounded.Read(pid, first) == wb &&
            bounded.Pool(first)->Visited() == std::vector<std::wstring>{wb}, "4 MiB tail bound");
    write(file, na + navigation(2, "/local/" + b) +
        "info rendererWindowFocused=true rendererWindowId=1\n");
    DesktopRoutes focused(local.wstring());
    require(focused.Read(pid, first) == wa && focused.Read(pid, second) == wb,
            "prefer focused renderer over last background navigation");
    DesktopRoutes race(local.wstring());
    require(race.Read(pid, second, []{return false;}) == L"" && !race.Pool(second) &&
            race.Read(pid, first, []{return true;}) == wa && race.Read(pid, second) == wb,
            "late focus after worker dispatch must not swap window bindings");
    std::cout << "PASS | bounded tail, partial and oversized lines, truncation and initial renderer focus\n";
}

} // namespace

void testDesktop() {
    TempLogs temp;
    discovery(temp.root / "locations");
    windows(temp.root / "windows");
    boundaries(temp.root / "boundaries");
}

} // namespace pulse

#ifndef PULSE_COMBINED_TESTS
int main() {
    try {
        pulse::testDesktop();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL | " << error.what() << '\n';
        return 1;
    }
}
#endif
