// Opt-in Win32 stress test. Link with strip, hover and dock as for strip_test.
// All messages target our own hidden, clipped children. No system input hooks.
#include "../strip.hpp"

#include <processsnapshot.h>
#include <psapi.h>
#include <array>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {

using pulse::InlineControl;
constexpr int burst = 2048, clicks = 64, moves = 128, resets = 32;
constexpr std::array<int, 6> scales{4, 5, 6, 8, 10, 12}; // quarter-DPI units
constexpr std::array<BYTE, 288 * 96 * 4> pixels{};

void check(bool ok, const char* text) {
    if (!ok) throw std::runtime_error(text);
}

template<class Predicate>
void waitFor(Predicate ready, const char* text) {
    const auto start = GetTickCount64();
    while (!ready()) {
        check(GetTickCount64() - start < 5000, text);
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        Sleep(1);
    }
}

bool local(HWND h) {
    DWORD pid{};
    return h && GetWindowThreadProcessId(h, &pid) && pid == GetCurrentProcessId();
}

bool clipped(HWND h) {
    HRGN r = CreateRectRgn(0, 0, 0, 0);
    if (!r) return false;
    const bool ok = GetWindowRgn(h, r) == NULLREGION;
    DeleteObject(r);
    return ok;
}

struct Host {
    HWND h;
    explicit Host(int x) : h(CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"",
        WS_POPUP | WS_DISABLED, x, 50, 850, 580, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr)) {
        check(local(h) && !IsWindowVisible(h), "failed to create a hidden local host");
        HRGN r = CreateRectRgn(0, 0, 0, 0);
        if (!r || !SetWindowRgn(h, r, FALSE)) {
            if (r) DeleteObject(r);
            DestroyWindow(h);
            throw std::runtime_error("cannot clip host");
        }
    }
    void destroy() {
        check(DestroyWindow(h) != 0, "host destruction");
        h = nullptr;
    }
    ~Host() { if (h) DestroyWindow(h); }
};

struct Worker {
    HANDLE h{};
    void track(HWND child) {
        check(local(child), "foreign child");
        h = OpenThread(SYNCHRONIZE, FALSE, GetWindowThreadProcessId(child, nullptr));
        check(h != nullptr, "cannot track control thread");
    }
    void verifyExit() const {
        check(WaitForSingleObject(h, 0) == WAIT_OBJECT_0, "control thread still alive");
    }
    ~Worker() { if (h) CloseHandle(h); }
};

struct Lane {
    const bool single;
    const int scale;
    const HWND first, second;
    std::atomic<int> left{0}, right{0}, received{0}, movedAt{0};
    std::atomic<bool> moving{false}, error{false};
    InlineControl control;

    Lane(bool ring, int dpi, HWND a, HWND b) : single(ring), scale(dpi), first(a), second(b),
        control([this](HWND h, UINT msg, POINT, int chip) { onInput(h, msg, chip); }, true, ring) {}

    RECT bounds(int s, int shift) const {
        int x = (single ? 620 : 180) + shift, y = 160 + shift / 2;
        return {x, y, x + (single ? 6 : 24) * s, y + (single ? 6 : 8) * s};
    }

    void present(HWND host, int s, int shift) {
        RECT r = bounds(s, shift);
        auto bytes = size_t(r.right - r.left) * (r.bottom - r.top) * 4;
        check(bytes <= pixels.size(), "invalid test frame");
        control.Present(host, GetCurrentProcessId(), r, 6 * s, s * .25, pixels.data(), bytes);
    }

    HWND settled(HWND host, int shift) {
        auto target = bounds(scale, shift);
        HWND child{};
        waitFor([&] {
            child = control.Handle();
            RECT r{};
            return child && GetParent(child) == host && GetWindowRect(child, &r) && EqualRect(&r, &target);
        }, "final placement timed out");
        check(local(child) && local(host) && !IsWindowVisible(child) && !IsWindowVisible(host) &&
              clipped(child) && clipped(host), "unsafe test surface");
        GUITHREADINFO info{sizeof(GUITHREADINFO)};
        check(GetGUIThreadInfo(GetWindowThreadProcessId(child, nullptr), &info) && !info.hwndFocus &&
              !info.hwndActive && !info.hwndCapture, "focus or capture changed");
        return child;
    }

    void post(HWND child, UINT msg, int x = 8, WPARAM keys = 0) {
        check(local(child) && child == control.Handle() && !IsWindowVisible(child), "unsafe input target");
        check(PostMessageW(child, msg, keys, MAKELPARAM(x, 8)) != 0, "queue input");
    }

    void onInput(HWND h, UINT msg, int chip) {
        if (msg == WM_LBUTTONUP) {
            if (chip != (single ? 1 : 1 + left % 4)) error = true;
            ++left;
        } else if (msg == WM_RBUTTONUP) {
            if (right == 1) {
                // These messages belong to a retired child, even if Clear and
                // Present are coalesced before the next worker iteration.
                post(h, WM_LBUTTONDOWN, 8, MK_LBUTTON);
                post(h, WM_LBUTTONUP);
                control.Clear();
                if (control.Handle()) error = true;
                present(second, scale, 20);
            }
            ++right;
        } else if (msg == WM_MOUSEMOVE && moving) {
            const int n = received + 1;
            if (n == 1) present(first, scale, 50);
            RECT r{}, target = bounds(scale, 50);
            if (!movedAt && GetWindowRect(h, &r) && EqualRect(&r, &target)) movedAt = n;
            if (n < burst) post(h, WM_MOUSEMOVE);
            received = n;
        }
    }

    void queueClicks(HWND h) {
        for (int i = 0; i < clicks; ++i) {
            int x = (single ? 3 : 3 + (i % 4) * 6) * scale;
            post(h, i % 2 ? WM_LBUTTONDOWN : WM_LBUTTONDBLCLK, x, MK_LBUTTON);
            post(h, WM_LBUTTONUP, x);
            // A drag past the threshold then back must not become a click.
            post(h, WM_LBUTTONDOWN, x, MK_LBUTTON);
            post(h, WM_MOUSEMOVE, x + 2 * scale, MK_LBUTTON);
            post(h, WM_LBUTTONUP, x);
        }
        post(h, WM_RBUTTONUP);
    }

    void barrier(int n) {
        waitFor([&] { return right >= n || error; }, "queued input timed out");
        check(!error && right == n && left == clicks, "misrouted, stale or lost input");
    }

    void beginBurst(HWND child) {
        moving = true;
        post(child, WM_MOUSEMOVE);
    }

    bool finishBurst(HWND child) {
        waitFor([&] { return received == burst; }, "continuous input stalled");
        moving = false;
        check(settled(first, 50) == child, "movement recreated child");
        return movedAt > 0 && movedAt < burst;
    }

    void switchHost(HWND child) {
        DWORD_PTR result{};
        check(local(child) && child == control.Handle() && GetParent(child) == first &&
              SendMessageTimeoutW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(8, 8),
                                  SMTO_ABORTIFHUNG, 2000, &result), "press before rebind");
        present(second, scale, 0);
    }

    void reopen(HWND previous) {
        HWND current = settled(second, 0);
        check(!IsWindow(previous), "old parent retained child");
        post(current, WM_LBUTTONUP); // release from previous host
        post(current, WM_RBUTTONUP); // clear and reopen within this callback
        barrier(2);
        HWND next = settled(second, 20);
        check(!IsWindow(current), "reentrant clear retained child");
        post(next, WM_RBUTTONUP);
        barrier(3);
    }
};

int runRound(int index) {
    Host first(40), second(100);
    Worker a, b;
    int starved = 0;
    {
        int scale = scales[index % scales.size()];
        Lane main(false, scale, first.h, second.h), side(true, scale, first.h, second.h);
        main.present(first.h, scale, 0);
        side.present(first.h, scale, 0);
        HWND m = main.settled(first.h, 0), s = side.settled(first.h, 0);
        a.track(m);
        b.track(s);
        HWND top = GetTopWindow(first.h);
        check(m != s && (top == m || top == s), "missing sibling");
        for (int i = 0; i < moves; ++i) {
            int dpi = i + 1 == moves ? scale : scales[i % scales.size()];
            main.present(first.h, dpi, i);
            side.present(first.h, dpi, i);
        }
        check(m == main.settled(first.h, moves - 1) && s == side.settled(first.h, moves - 1) &&
              top == GetTopWindow(first.h), "resize recreated or reordered siblings");
        main.queueClicks(m);
        side.queueClicks(s);
        main.barrier(1);
        side.barrier(1);
        main.beginBurst(m);
        side.beginBurst(s);
        starved += !main.finishBurst(m);
        starved += !side.finishBurst(s);
        main.switchHost(m);
        side.switchHost(s);
        main.reopen(m);
        side.reopen(s);
        check(!GetTopWindow(first.h), "first host not empty");
        m = main.control.Handle();
        s = side.control.Handle();
        second.destroy();
        waitFor([&] {
            return !main.control.Handle() && !side.control.Handle() && !IsWindow(m) && !IsWindow(s);
        }, "destroyed parent retained children");
        for (int i = 0; i < resets; ++i) {
            main.present(first.h, scale, i);
            side.present(first.h, scale, i);
            main.control.Clear();
            side.control.Clear();
            check(!main.control.Handle() && !side.control.Handle(), "clear did not invalidate both handles");
        }
        main.present(first.h, scale, 0);
        side.present(first.h, scale, 0);
        main.settled(first.h, 0);
        side.settled(first.h, 0);
    } // Exit with both children still attached.
    check(!GetTopWindow(first.h), "orphan child after destruction");
    a.verifyExit();
    b.verifyExit();
    return starved;
}

void sample(int round) {
    HANDLE process = GetCurrentProcess();
    HPSS snapshot{};
    PSS_THREAD_INFORMATION threads{};
    check(PssCaptureSnapshot(process, PSS_CAPTURE_THREADS, 0, &snapshot) == ERROR_SUCCESS, "thread snapshot");
    auto status = PssQuerySnapshot(snapshot, PSS_QUERY_THREAD_INFORMATION, &threads, sizeof(threads));
    check(PssFreeSnapshot(process, snapshot) == ERROR_SUCCESS && status == ERROR_SUCCESS, "thread query");
    PROCESS_MEMORY_COUNTERS_EX memory{};
    DWORD handles{};
    check(GetProcessHandleCount(process, &handles) &&
          GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)),
          "process counters");
    std::cout << "round=" << round << " threads=" << threads.ThreadsCaptured << " handles=" << handles
              << " USER=" << GetGuiResources(process, GR_USEROBJECTS)
              << " GDI=" << GetGuiResources(process, GR_GDIOBJECTS)
              << " privateKiB=" << memory.PrivateUsage / 1024 << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    try {
        char* end{};
        const long rounds = argc == 2 ? std::strtol(argv[1], &end, 10) : 20;
        check(argc <= 2 && (!end || !*end) && rounds > 0 && rounds <= 10000, "usage: strip_stress [1..10000]");
        const auto start = GetTickCount64();
        int starved = 0;
        for (int i = 1; i <= rounds; ++i) {
            starved += runRound(i - 1);
            if (i <= 2 || i % 10 == 0 || i == rounds) sample(i);
        }
        std::cout << "rounds=" << rounds << " workersJoined=" << rounds * 2 << " resizeMoves=" << rounds * 2 * moves
                  << " clicks=" << rounds * 2 * clicks << " drags=" << rounds * 2 * clicks
                  << " burstMessages=" << rounds * 2 * burst << " starved=" << starved
                  << " rebinds=" << rounds * 2 << " callbackReopens=" << rounds * 2
                  << " destroyedHostsWithChildren=" << rounds << " rapidClears=" << rounds * 2 * resets
                  << " elapsedMs=" << GetTickCount64() - start << std::endl;
        check(!starved, "continuous input starved pending layouts");
        std::cout << "PASS | isolated dual-strip stress\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL | " << error.what() << '\n';
        return 1;
    }
}
