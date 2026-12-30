#include "../strip.hpp"

#include <algorithm>
#include <atomic>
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

// Keep the input queue nonempty while a layout update is pending. A child
// that drains all input before checking its wake event cannot move in time.
void testPendingMove(HWND host) {
    constexpr int count = 2048;
    const RECT start{90, 100, 186, 132}, target{140, 120, 236, 152};
    const std::vector<BYTE> pixels(96 * 32 * 4, 0);
    std::atomic<int> received{0}, movedAt{0};
    InlineControl* owner = nullptr;
    auto present = [&](RECT r) {
        owner->Present(host, GetCurrentProcessId(), r, 24, 1, pixels.data(), pixels.size());
    };
    InlineControl control([&](HWND h, UINT msg, POINT, int) {
        if (msg != WM_MOUSEMOVE) return;
        const int n = received + 1;
        if (n == 1) present(target);
        RECT actual{};
        if (!movedAt && GetWindowRect(h, &actual) && EqualRect(&actual, &target)) movedAt = n;
        if (n < count && !PostMessageW(h, WM_MOUSEMOVE, 0, MAKELPARAM(12, 16))) {
            received = -1;
            return;
        }
        received = n;
    }, true);
    owner = &control;
    present(start);
    waitFor([&] { return control.Handle() != nullptr; }, "backlog child creation");
    HWND child = control.Handle();
    verifyChild(host, child);
    check(PostMessageW(child, WM_MOUSEMOVE, 0, MAKELPARAM(12, 16)) != 0, "queue first event");
    waitFor([&] { return received == count || received < 0; }, "input queue stalled");
    check(received == count, "failed to queue input burst");
    check(movedAt > 0 && movedAt < count, "continuous input starved a pending layout");
    control.Clear();
    waitFor([&] { return !IsWindow(child); }, "orphan backlog child");
}

} // namespace

void testStrip() {
    TestHost host;
    Recorder recorder;
    auto record = [&](HWND h, UINT msg, POINT pt, int chip) {
        recorder.add(h, msg, pt, chip);
    };
    InlineControl strip(record, true);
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
    auto sendTo = [&](HWND target, UINT message, POINT screen, WPARAM keys = 0) {
        check(owned(target) && GetParent(target) == host.h, "never send events to other windows");
        check(ScreenToClient(target, &screen) != 0, "screen coordinates");
        DWORD_PTR result{};
        check(SendMessageTimeoutW(target, message, keys, MAKELPARAM(screen.x, screen.y),
                  SMTO_ABORTIFHUNG, 2000, &result) != 0, "test message timeout");
        if (message == WM_MOUSEACTIVATE) check(result == MA_NOACTIVATE, "strip stole activation");
    };
    auto send = [&](UINT message, POINT screen, WPARAM keys = 0) {
        sendTo(child, message, screen, keys);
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
    InlineControl ring(record, true, true);
    const std::vector<BYTE> circle(60 * 80 * 4, 0xff);
    auto placeRing = [&](int dx) {
        RECT target{680 + dx, 200, 740 + dx, 280};
        ring.Present(host.h, pid, target, 60, 2.5, circle.data(), circle.size());
        waitFor([&] {
            RECT actual{};
            return ring.Handle() && GetWindowRect(ring.Handle(), &actual) && EqualRect(&actual, &target);
        }, "ring did not reach requested bounds");
        verifyChild(host.h, ring.Handle());
    };
    placeRing(0);
    HWND side = ring.Handle(), top = GetTopWindow(host.h);
    check(side != child && (top == side || top == child), "separate controls on one host");
    for (int n = 1; n <= 8; ++n) {
        layout(26, 2.5, n);
        check(GetTopWindow(host.h) == top, "main strip reordered its sibling");
        placeRing(n);
        check(GetTopWindow(host.h) == top, "ring reordered its sibling");
    }
    check(strip.Handle() == child && ring.Handle() == side, "dual movement recreated children");
    // External layout can move or resize a child without changing its last
    // requested frame. Presenting identical pixels must repair both cases.
    auto disturb = [&](HWND h, int dx, int dy, int dw, int dh) {
        verifyChild(host.h, h);
        RECT r{};
        check(GetWindowRect(h, &r) != 0, "read hidden child rectangle");
        POINT origin{r.left, r.top};
        check(ScreenToClient(host.h, &origin) != 0, "child origin in test host");
        check(SetWindowPos(h, nullptr, origin.x + dx, origin.y + dy,
                           r.right - r.left + dw, r.bottom - r.top + dh,
                           SWP_NOACTIVATE | SWP_NOZORDER | SWP_HIDEWINDOW) != 0,
              "disturb hidden test child");
    };
    disturb(side, 17, 9, 0, 0);
    placeRing(8);
    disturb(child, 0, 0, 22, 3);
    layout(26, 2.5, 8);
    check(strip.Handle() == child && ring.Handle() == side && GetTopWindow(host.h) == top,
          "restoring child geometry changed handles or stacking");

    // The parent can move between the tracker's read and the two separate
    // presentations. Both submissions must use the measured client origin.
    RECT captured{}, one{};
    check(GetWindowRect(host.h,&captured) && GetWindowRect(side,&one),"capture motion frame");
    for(int dx : {70, -110, 0}){
        check(SetWindowPos(host.h,nullptr,captured.left+dx,captured.top+dx/2,0,0,
                           SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSIZE|SWP_HIDEWINDOW)!=0,"move test parent");
        RECT want=rect, right=one;
        OffsetRect(&want,dx,dx/2); OffsetRect(&right,dx,dx/2);
        // Force placement to run instead of passing on automatic OS movement.
        disturb(side,4,2,0,0);
        disturb(child,-3,1,0,0);
        strip.Present(host.h,pid,rect,stride,2.5,pixels.data(),pixels.size(),&captured);
        ring.Present(host.h,pid,one,60,2.5,circle.data(),circle.size(),&captured);
        waitFor([&]{
            RECT left{},actual{};
            return GetWindowRect(child,&left)&&GetWindowRect(side,&actual)&&
                   EqualRect(&left,&want)&&EqualRect(&actual,&right);
        },"old screen origin overwrote parent-relative positions");
        verifyChild(host.h,child);verifyChild(host.h,side);
    }

    for (int chip = 1; chip <= 4; ++chip) {
        POINT pt = centre(chip);
        send(WM_LBUTTONDOWN, pt, MK_LBUTTON);
        send(WM_LBUTTONUP, pt);
        recorder.expect(child, WM_LBUTTONUP, pt, chip);
    }
    for (POINT pt : {POINT{688,200}, POINT{717,239}, POINT{718,240}, POINT{747,279}}) {
        sendTo(side, WM_LBUTTONDOWN, pt, MK_LBUTTON);
        sendTo(side, WM_LBUTTONUP, pt);
        recorder.expect(side, WM_LBUTTONUP, pt, 1);
    }
    sendTo(side, WM_LBUTTONDOWN, {688,240}, MK_LBUTTON);
    placeRing(24);
    sendTo(side, WM_LBUTTONUP, {688,240});
    recorder.expect(side, WM_LBUTTONUP, {688,240}, 1);
    for (POINT dest : {POINT{703,240}, POINT{714,240}}) {
        sendTo(side, WM_LBUTTONDOWN, {704,240}, MK_LBUTTON);
        sendTo(side, WM_LBUTTONUP, dest);
    }
    sendTo(side, WM_LBUTTONDOWN, {734,240}, MK_LBUTTON);
    sendTo(side, WM_CANCELMODE, {734,240});
    sendTo(side, WM_LBUTTONUP, {734,240});
    recorder.noClicks();
    ring.Clear();
    waitFor([&] { return !ring.Handle() && !IsWindow(side); }, "orphan ring");
    verifyChild(host.h, child);
    placeRing(0);
    side = ring.Handle();
    strip.Clear();
    waitFor([&] { return !IsWindow(child); }, "orphan test child");
    verifyChild(host.h, side);
    sendTo(side, WM_LBUTTONDOWN, {710,240}, MK_LBUTTON);
    sendTo(side, WM_LBUTTONUP, {710,240});
    recorder.expect(side, WM_LBUTTONUP, {710,240}, 1);
    ring.Clear();
    waitFor([&] { return !IsWindow(side); }, "orphan second ring");
    testPendingMove(host.h);
    std::cout << "PASS | isolated transparent DirectComposition child, 6 scales, 120 clicks, "
                 "8 resize/jitter clicks, 40 rapid clicks, 128 moves, cancellation, right click, "
                 "dual strips, single ring, move/size repair, stable stacking, independent cleanup, no focus or capture, "
                 "layout during 2048 queued moves\n";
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
