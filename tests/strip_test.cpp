#include "../strip.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace pulse {
namespace {

void check(bool value, const char* note) {
    if (!value) throw std::runtime_error(note);
}

template<class Fn>
void waitFor(Fn ready, const char* note) {
    ULONGLONG start = GetTickCount64();
    while (!ready()) {
        check(GetTickCount64() - start < 4000, note);
        // Service synchronous messages from our own child window during
        // creation and destruction. No real pointer or keyboard events.
        MSG msg{};
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        Sleep(1);
    }
}

bool emptyClip(HWND h) {
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region) return false;
    bool empty = GetWindowRgn(h, region) == NULLREGION;
    DeleteObject(region);
    return empty;
}

struct TestHost {
    HWND h = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"",
        WS_POPUP | WS_DISABLED, 40, 50, 850, 580, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    TestHost() {
        check(h && !IsWindowVisible(h), "hidden test host");
        HRGN empty = CreateRectRgn(0, 0, 0, 0);
        if (!empty || !SetWindowRgn(h, empty, FALSE)) {
            if (empty) DeleteObject(empty);
            DestroyWindow(h);
            throw std::runtime_error("cannot mask test host");
        }
    }
    ~TestHost() { DestroyWindow(h); }
};

bool owned(HWND h) {
    DWORD pid{};
    return h && GetWindowThreadProcessId(h, &pid) && pid == GetCurrentProcessId();
}

void verifyChild(HWND host, HWND child) {
    check(owned(child) && owned(host) && GetParent(child) == host, "test child ownership");
    const LONG style = GetWindowLongW(child, GWL_STYLE), ex = GetWindowLongW(child, GWL_EXSTYLE);
    check((style & WS_CHILD) && !(style & WS_VISIBLE) && !(ex & WS_EX_TOPMOST) &&
          (ex & WS_EX_NOACTIVATE) && (ex & WS_EX_NOREDIRECTIONBITMAP), "embedded child styles");
    check(!IsWindowVisible(child) && emptyClip(child) && emptyClip(host), "hidden and clipped test surfaces");
    GUITHREADINFO info{sizeof(GUITHREADINFO)};
    check(GetGUIThreadInfo(GetWindowThreadProcessId(child, nullptr), &info) &&
          !info.hwndFocus && !info.hwndCapture && !info.hwndActive, "test child activated or captured input");
}

struct Event {
    HWND sender;
    UINT message;
    POINT screen;
    int chip;
};

struct Recorder {
    std::mutex lock;
    std::vector<Event> events;

    void add(HWND h, UINT message, POINT pt, int chip) {
        std::lock_guard<std::mutex> guard(lock);
        events.push_back({h, message, pt, chip});
    }
    void expect(HWND h, UINT message, POINT pt, int chip) {
        std::lock_guard<std::mutex> guard(lock);
        check(events.size() == 1, "expected exactly one native callback");
        const auto& event = events.front();
        check(event.sender == h && event.message == message && event.chip == chip &&
              event.screen.x == pt.x && event.screen.y == pt.y, "wrong native input target");
        events.clear();
    }
    void noClicks() {
        std::lock_guard<std::mutex> guard(lock);
        for (const auto& event : events) check(event.message == WM_MOUSEMOVE, "cancelled click opened a card");
        events.clear();
    }
};

} // namespace

void testStrip() {
    TestHost host;
    Recorder recorder;
    InlineControl strip([&](HWND h, UINT msg, POINT pt, int chip) {
        recorder.add(h, msg, pt, chip);
    }, true);
    const auto pid = GetCurrentProcessId();
    RECT rect{};
    double stride{};
    auto layout = [&](int pitch, double dpi, int dx = 0) {
        int w = int(std::lround(std::min(pitch * 4 + 2, pitch * 3 + 20) * dpi));
        int h = 2 * int(std::lround(16 * dpi));
        stride = pitch * dpi;
        int x = 610 + dx - w, y = 240 - h / 2;
        rect = {x, y, x + w, y + h};
        // The isolated path enforces transparent pixels, even for nonzero input.
        std::vector<BYTE> data(size_t(w) * h * 4, 0xff);
        strip.Present(host.h, pid, rect, stride, dpi, data.data(), data.size());
        waitFor([&] {
            RECT actual{};
            return strip.Handle() && GetWindowRect(strip.Handle(), &actual) && EqualRect(&actual, &rect);
        }, "child did not reach requested bounds");
        verifyChild(host.h, strip.Handle());
    };
    layout(26, 2.5);
    HWND child = strip.Handle();
    auto send = [&](UINT message, POINT screen, WPARAM keys = 0) {
        check(owned(child) && GetParent(child) == host.h, "never send events to other windows");
        check(ScreenToClient(child, &screen) != 0, "screen coordinates");
        DWORD_PTR result{};
        check(SendMessageTimeoutW(child, message, keys, MAKELPARAM(screen.x, screen.y),
                  SMTO_ABORTIFHUNG, 2000, &result) != 0, "test message timeout");
        if (message == WM_MOUSEACTIVATE) check(result == MA_NOACTIVATE, "strip stole activation");
    };
    auto centre = [&](int id) {
        return POINT{LONG(std::lround((rect.left + rect.right) * .5 + (id - 2.5) * stride)),
                     (rect.top + rect.bottom) / 2};
    };
    send(WM_MOUSEACTIVATE, centre(1));
    for (double dpi : {1.0, 1.25, 1.5, 2.0, 2.5, 3.0}) {
        for (int pitch : {8, 13, 16, 20, 26}) {
            layout(pitch, dpi);
            check(child == strip.Handle(), "resize recreated child");
            for (int chip = 1; chip <= 4; ++chip) {
                POINT pt = centre(chip);
                send(WM_LBUTTONDOWN, pt, MK_LBUTTON);
                send(WM_LBUTTONUP, pt);
                recorder.expect(child, WM_LBUTTONUP, pt, chip);
            }
        }
    }
    for (int chip = 1; chip <= 4; ++chip) {
        layout(26, 2.5);
        POINT pt = centre(chip);
        send(WM_LBUTTONDOWN, pt, MK_LBUTTON);
        verifyChild(host.h, child);
        layout(20, 2.5);
        send(WM_LBUTTONUP, pt);
        recorder.expect(child, WM_LBUTTONUP, pt, chip);
        // Jitter accepted on both axes independently, including double clicks.
        pt = centre(chip);
        send(WM_LBUTTONDBLCLK, pt, MK_LBUTTON);
        pt.x += 6; pt.y += 6;
        send(WM_MOUSEMOVE, pt, MK_LBUTTON);
        send(WM_LBUTTONUP, pt);
        recorder.expect(child, WM_LBUTTONUP, pt, chip);
    }
    for (int i = 0; i < 40; ++i) {
        int chip = 1 + i % 2;
        POINT pt = centre(chip);
        send(i % 4 < 2 ? WM_LBUTTONDOWN : WM_LBUTTONDBLCLK, pt, MK_LBUTTON);
        send(WM_LBUTTONUP, pt);
        recorder.expect(child, WM_LBUTTONUP, pt, chip);
    }
    POINT first = centre(1), second = centre(2);
    send(WM_MOUSEMOVE, first);
    recorder.expect(child, WM_MOUSEMOVE, first, 0);
    send(WM_RBUTTONDOWN, second, MK_RBUTTON);
    send(WM_RBUTTONUP, second);
    recorder.expect(child, WM_RBUTTONUP, second, 0);
    for (UINT cancel : {WM_CANCELMODE, WM_CAPTURECHANGED, WM_RBUTTONDOWN, WM_MOUSEMOVE}) {
        send(WM_LBUTTONDOWN, first, MK_LBUTTON);
        send(cancel, first);
        send(WM_LBUTTONUP, first);
    }
    send(WM_LBUTTONDOWN, first, MK_LBUTTON);
    send(WM_MOUSEMOVE, second, MK_LBUTTON);
    send(WM_LBUTTONUP, first);
    send(WM_LBUTTONDOWN, first, MK_LBUTTON);
    send(WM_LBUTTONUP, second);
    send(WM_LBUTTONUP, first);
    recorder.noClicks();

    // Coalesce a burst of positions and verify the final placement without
    // ever creating a second window for this host.
    const std::vector<BYTE> pixels(245 * 80 * 4, 0);
    for (int n = 0; n < 128; ++n) {
        RECT target{110 + n, 200, 355 + n, 280};
        strip.Present(host.h, pid, target, 65, 2.5, pixels.data(), pixels.size());
    }
    layout(26, 2.5, 15);
    check(strip.Handle() == child, "motion recreated child");
    first = centre(1);

    // A stale mouse-down must not survive a hide/reopen pair, even when the
    // two layout changes are coalesced before the worker sees them.
    send(WM_LBUTTONDOWN, first, MK_LBUTTON);
    strip.Clear();
    check(!strip.Handle(), "clear should invalidate published handle immediately");
    layout(26, 2.5);
    child = strip.Handle();
    send(WM_LBUTTONUP, first);
    recorder.noClicks();
    strip.Present(host.h, pid, rect, stride, 2.5, pixels.data(), pixels.size() - 1);
    waitFor([&] { return !strip.Handle() && !IsWindow(child); }, "malformed image retained test child");
    layout(26, 2.5);
    child = strip.Handle();
    strip.Clear();
    waitFor([&] { return !IsWindow(child); }, "orphan test child");
    std::cout << "PASS | isolated transparent DirectComposition child, 6 scales, 120 clicks, "
                 "8 resize/jitter clicks, 40 rapid clicks, 128 moves, cancellation, right click, no focus or capture\n";
}

} // namespace pulse

#ifndef PULSE_TEST_SUITE
int main() {
    try {
        pulse::testStrip();
    } catch (const std::exception& error) {
        std::cerr << "FAIL | " << error.what() << '\n';
        return 1;
    }
}
#endif
