#include "../dock.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace pulse;

void check(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
}
int px(double value) { return static_cast<int>(std::nearbyint(value)); }
int whole(double value) { return static_cast<int>(value); }

void motionCases(double s) {
    SelectorMotion motion;
    const auto place = [s](int x, int y) {
        Dock d;
        d.Picker = px(x*s);
        d.ModelMid = px(y*s);
        return d;
    };
    auto live = place(1072, 779), stray = place(450, 367);
    check(motion.Accept(nullptr, live, false, s, 0), "initial selector delayed");
    for (int i = 0; i < 200; ++i) {
        int at = 1 + 200*i;
        check(!motion.Accept(&live, stray, false, s, at), "single bad row accepted");
        check(motion.Accept(&live, live, false, s, at+60), "normal row delayed");
        check(!motion.Accept(&live, stray, false, s, at+120), "stale candidate remembered");
        motion.Reset();
    }
    check(motion.Accept(&live, place(600, 779), false, s, 41000), "sidebar lag");
    check(motion.Accept(&live, place(1072, 738), false, s, 41020), "small vertical correction delayed");
    check(!motion.Accept(&live, stray, false, s, 41100) && !motion.Accept(&live, stray, false, s, 41120),
          "candidate accepted too soon");
    check(!motion.Accept(&live, place(750, 367), false, s, 41160), "different target confirmed");
    check(motion.Accept(&live, place(749, 366), false, s, 41220), "stable new row rejected");
    check(!motion.Accept(&live, stray, false, s, 42000) && !motion.Accept(&live, stray, false, s, 43000),
          "expired read reused");
    check(motion.Accept(&live, stray, true, s, 43001), "real window movement delayed");
}

void typing(double s) {
    const auto layout = [s](int offset) {
        Dock d;
        d.Picker = whole(550*s) + offset;
        d.LastIcon = Dock::LastCenter(whole(550*s), s, false) + offset;
        d.Left = d.MeasuredLeft = whole(140*s) + offset;
        d.ComposerRight = d.MeasuredRight = whole(765*s) + offset;
        d.Scale = s;
        d.ModelMid = whole(342*s);
        d.Center = whole(341*s);
        return d;
    };
    DockFilter gate;
    Dock live = layout(0), good = layout(0);
    std::int64_t ms = 0;
    for (int i = 0; i < 240; ++i) {
        auto cut = layout(0);
        cut.MeasuredRight = cut.ComposerRight -= whole((120 + i%100)*s);
        cut.Picker -= whole(98*s);
        cut.LastIcon -= whole(98*s);
        cut.Obscured = i%3 == 0;
        check(gate.Observe(live, cut, i%2 == 0, true, i%3 == 1, s, ms += 185) &&
              live.Picker == good.Picker && live.ModelMid == good.ModelMid && live.LastIcon == good.LastIcon,
              "typing moved or hid status icons");
    }
    check(gate.Observe(live, good, true, true, false, s, ms += 500), "IME closed");
    auto moved = layout(whole(-80*s));
    check(gate.Observe(live, moved, true, true, true, s, ms += 185) && live.LastIcon == good.LastIcon,
          "lost icons during covered pane transition");
    check(gate.Observe(live, moved, true, true, false, s, ms += 500) && live.LastIcon == moved.LastIcon,
          "first clear sample after IME");
    auto resized = moved;
    resized.MeasuredRight -= whole(40*s);
    check(gate.Observe(live, resized, false, true, false, s, ms += 370) && live.LastIcon == moved.LastIcon,
          "partial edge cleared last position");
}

void alternatingPanes(double s) {
    check(!Dock::PopupSize(3840, 2039, s) && Dock::PopupSize(whole(244*s), whole(46*s), s), "popup classification");
    Dock live;
    DockFilter gate;
    std::minstd_rand rng(107);
    bool shown = false;
    std::int64_t ms = 0;
    for (int i = 0; i < 1000; ++i) {
        int left = whole((i%2 == 0 ? 550 : 96)*s);
        int right = left + whole((i%2 == 0 ? 630 : 420)*s);
        int picker = right - whole((135 + rng()%92)*s);
        int center = whole(400*s);
        Dock sample;
        sample.MeasuredLeft = sample.Left = left;
        sample.MeasuredRight = sample.ComposerRight = right;
        sample.Picker = picker;
        sample.NativeRing = i%3 == 0;
        sample.ModelMid = center;
        sample.LastIcon = Dock::LastCenter(picker, s, sample.NativeRing);
        int old = live.Picker;
        for (int j = 0; j < 5; ++j)
            check(gate.Observe(live, sample, false, shown, true, s, ms += 185) == shown && live.Picker == old,
                  "lost or moved during pane transition");
        ms += 500;
        check(gate.Observe(live, sample, false, shown, false, s, ms += 185) == shown, "gap during partial measurement");
        shown = gate.Observe(live, sample, true, shown, false, s, ms += 185);
        check(shown && live.LastIcon == sample.LastIcon && live.ModelMid == center, "settled anchor");
        const int pitch = std::min(26, (live.Available(s) - 2) / 4);
        const int width = whole(std::ceil((4*pitch + 2)*s));
        const int stripX = live.StripX(width, pitch, s);
        check(stripX >= left - 1 && stripX + width < picker, "strip overlap");
        for (int j = 0; j < 8; ++j) {
            sample.ModelMid = center + static_cast<int>(rng()%3) - 1;
            check(gate.Update(live, &sample, true, false, s, ms += 185) && live.ModelMid == center, "vertical drift");
        }
    }
}

void stable(double s) {
    DockFilter filter;
    Dock live;
    const auto layout = [s](int x) {
        Dock d;
        d.Left = 100;
        d.Picker = x;
        d.LastIcon = Dock::LastCenter(x, s, false);
        d.ComposerRight = x + whole(180*s);
        d.ModelMid = whole(330*s);
        d.Scale = s;
        return d;
    };
    int full = whole(740*s), narrow = whole(435*s);
    auto current = layout(full), pane = layout(narrow);
    check(!filter.Update(live, &current, false, false, s, 0) && filter.Waiting() &&
          filter.Update(live, &current, false, false, s, 185) && !filter.Waiting(), "first lock");
    std::int64_t ms = 200;
    for (int i = 0; i < 10; ++i) {
        auto step = layout(full - whole(30*i*s));
        check(filter.Update(live, &step, true, false, s, ms += 185) && live.Picker == full, "pane animation moved strip");
    }
    filter.Update(live, &pane, true, false, s, ms += 185);
    filter.Update(live, &pane, true, false, s, ms += 185);
    check(live.Picker == narrow, "pane never settled");
    for (int i = 0; i < 50; ++i) {
        auto p = layout(narrow + i%3 - 1);
        p.ModelMid += i%3 - 1;
        check(filter.Update(live, &p, true, false, s, ms += 370) &&
              live.Picker == narrow && live.ModelMid == pane.ModelMid, "jitter");
        check(filter.Update(live, &current, true, true, s, ms += 370) &&
              filter.Update(live, nullptr, true, true, s, ms += 370) && live.Picker == narrow, "candidate overlay");
    }
    for (int i = 0; i < 4; ++i)
        check(filter.Update(live, nullptr, true, false, s, ms += 370), "brief occlusion");
    filter.Update(live, &current, true, false, s, ms += 185);
    check(live.Picker == narrow, "one-frame false positive");
    filter.Update(live, &current, true, false, s, ms += 185);
    check(live.Picker == full, "closing file pane");
    filter.Update(live, nullptr, true, false, s, ms += 185);
    check(filter.Update(live, nullptr, true, false, s, ms += 60000) && live.Picker == full, "expired valid anchor");
}

// Simulated controls only. These tests never read or modify the desktop.
struct Surface {
    int w, h;
    std::vector<std::uint32_t> pixels;
    Surface(int width, int height, std::uint32_t color = 0x343435) :
        w(width), h(height), pixels(static_cast<std::size_t>(w)*h, color) {}
    void fill(int x, int y, int width, int height, std::uint32_t color) {
        check(x >= 0 && y >= 0 && x + width <= w && y + height <= h, "invalid fixture");
        for (int j = y; j < y + height; ++j) std::fill_n(pixels.begin() + j*w + x, width, color);
    }
    void ring(double x, double y, double s, std::uint32_t color) {
        const int r = whole(std::ceil(6*s));
        for (int j = px(y) - r; j <= px(y) + r; ++j)
            for (int i = px(x) - r; i <= px(x) + r; ++i) {
                const double d = (i - x)*(i - x) + (j - y)*(j - y);
                if (d >= 16*s*s && d <= 36*s*s) pixels[j*w+i] = color;
            }
    }
    DockPixels band() const { return {pixels.data(), w, h}; }
};

void toggle(int modelWidth, double s) {
    int y = whole(90*s), picker = whole((715 - modelWidth)*s);
    bool previous = false;
    for (int pass = 0; pass < 8; ++pass) {
        const bool native = pass == 1 || pass == 2 || pass == 4 || pass == 6;
        Surface b(whole(740*s), whole(132*s));
        for (int i = 0; i < modelWidth - 76; i += 6)
            b.fill(picker + whole(i*s), y - whole(4*s), std::max(2, whole(3*s)), whole(9*s), 0xffffff);
        if (native) b.ring(picker - 21*s, y, s, 0x444446);
        b.ring(picker - (previous ? 48 : 15)*s, y, s, 0x9b9da2);
        const int label = b.band().PickerEdge(whole(715*s), 40, y, 52, s);
        const int ring = b.band().RingCenter(label, y, 52, s);
        check(std::abs(label - picker) <= 3 && (ring != 0) == native, "context ring classification");
        previous = native;
    }
}

void placement(int modelWidth, double s) {
    for (int dy : {-1, 0, 1, 2, 3}) {
        int x = whole((715 - modelWidth)*s), y = whole(60*s);
        int height = whole(10*s), top = y - height/2 + dy;
        Surface b(whole(740*s), whole(112*s));
        for (int i = 0; i < 60; i += 6)
            b.fill(x + whole(i*s), top, std::max(2, whole(3*s)), height, 0xffffff);
        int center = b.band().ModelLine(x, y, 52, s);
        check(std::abs(center - top - height*0.5) <= 0.51, "label centre");
        for (bool on : {false, true, false}) {
            Dock d;
            d.Picker = x;
            d.LastIcon = Dock::LastCenter(x, s, on);
            const int width = whole(std::ceil(106*s));
            const double gray = d.StripX(width, 26, s) + width*0.5 + 1.5*26*s;
            check(std::abs(gray - (x - (on ? 47 : 21)*s)) <= 1.01, "last icon centre");
        }
    }
}

void completeBand(double s, bool light) {
    Surface b(px(760*s), px(157*s), light ? 0xbababa : 0x181818);
    const std::uint32_t paper = light ? 0xf0f0f0 : 0x343435;
    const std::uint32_t ink = light ? 0x202020 : 0xffffff;
    const int plus = px(62*s), right = px(706*s), radius = px(22*s);
    const int edge = px(139*s), center = edge - px(21.2*s), picker = px(525*s);
    b.fill(plus - radius, px(18*s), right - plus + radius, edge - px(18*s) - px(10*s), paper);
    b.fill(plus, edge - px(10*s), right - radius - plus, px(10*s) + 1, paper);
    const int arm = px(6*s), half = px(s);
    b.fill(plus - arm, center - half, 2*arm, 2*half, ink);
    b.fill(plus - half, center - arm, 2*half, 2*arm, ink);
    Dock probe;
    check(!probe.Match(b.pixels.data(), b.w, b.h, s), "guessed missing model label");
    for (int i = 0; i < 90; i += 6) b.fill(picker + px(i*s), center - px(4*s), px(3*s), px(10*s), ink);
    for (bool usage : {false, true, false}) {
        probe.ShowUsage = usage;
        check(probe.Match(b.pixels.data(), b.w, b.h, s), "full band not recognized");
        check(std::abs(probe.Picker - picker) <= 1 && std::abs(probe.ModelMid - center - s) <= 1 &&
              probe.NativeRing == usage && probe.LastIcon == Dock::LastCenter(picker, s, usage), "full band anchor");
    }
    // Keep the exact same lower edge, plus glyph and even a plausible model
    // label. A one-line prompt still has no separate row for Pulse.
    Surface compact=b;
    compact.fill(0,0,b.w,center-radius,light ? 0xbababa : 0x181818);
    Dock oneLine;
    check(!oneLine.Match(compact.pixels.data(),compact.w,compact.h,s),"compact prompt mistaken for a toolbar");
    const int ox = -b.w, oy = -200;
    Dock previous;
    previous.CopyGeometry(probe);
    previous.Reframe({0, 0, b.w, b.h}, {ox, oy, ox + b.w, oy + b.h}, 1);
    check(previous.Picker == picker + ox && previous.ModelMid == probe.ModelMid + oy &&
          previous.LastIcon == probe.LastIcon + ox && previous.Available(s) == probe.Available(s), "negative monitor shift");
    Dock translated;
    check(translated.Match(b.pixels.data(), b.w, b.h, s, &previous, ox, oy) &&
          std::abs(translated.MeasuredLeft - previous.Left) <= 1 &&
          std::abs(translated.MeasuredRight - previous.ComposerRight) <= 1 &&
          !translated.UnsafeAfterLayout(previous, s), "stable translated image");
    Dock changed = previous;
    changed.ComposerRight -= px(40*s);
    check(translated.UnsafeAfterLayout(changed, s), "stale negative monitor position");
    // A partial overlay leaves the baseline visible. A wider one hides
    // the baseline too, so the previous background is the remaining clue.
    b.fill(picker - px(35*s), center - px(7*s), px(80*s), px(12*s), ink);
    check(!probe.Match(b.pixels.data(), b.w, b.h, s, &previous, ox, oy) && probe.Obscured, "missed narrow overlay");
    b.fill(picker - px(130*s), center - px(20*s), b.w - picker + px(130*s), b.h - center + px(20*s), ink);
    check(!probe.Match(b.pixels.data(), b.w, b.h, s, &previous, ox, oy) && probe.Obscured, "missed wide overlay");
    Dock zoom = previous;
    zoom.Reframe({ox, oy, ox + b.w, oy + b.h}, {0, 0, 2*b.w, 2*b.h}, 2.0);
    check(zoom.Picker == 2*picker && zoom.ModelMid == 2*(previous.ModelMid - oy) &&
          zoom.LastIcon == 2*(previous.LastIcon - ox) && zoom.Scale == 2*previous.Scale, "migration to another DPI");
    zoom.Reset();
    check(zoom.Picker == 0 && zoom.LastIcon == 0 && !zoom.NativeRing, "cleared position");
}

} // namespace

int main() {
    try {
        check(ContextOption::Parse("[desktop]\nshow-context-window-usage = false # off") == false &&
              ContextOption::Parse("\xef\xbb\xbf[desktop]\r\nshow-context-window-usage = true") == true &&
              ContextOption::Parse("desktop.show-context-window-usage=TRUE\n") == true &&
              !ContextOption::Parse("[other]\nshow-context-window-usage = false") &&
              !ContextOption::Parse("[desktop]\nshow-context-window-usage = \"false\""), "context option");
        for (double s : {1.0, 1.25, 1.5, 2.0, 2.5, 3.0}) {
            motionCases(s);
            typing(s);
            alternatingPanes(s);
            stable(s);
            completeBand(s, false);
            completeBand(s, true);
            for (int width : {130, 168, 197, 235}) {
                toggle(width, s);
                placement(width, s);
            }
        }
        std::puts("PASS | 1200 transient jumps rejected, stable row confirmed, immediate horizontal motion");
        std::puts("PASS | 1440 typing frames with IME and coverage changes, 6000 pane layouts / 90000 observations");
        std::puts("PASS | context option, 192 toggles, 360 placements across six DPI scales");
        std::puts("PASS | dark and light fixtures, compact prompt, missing picker, narrow/wide popups, negative monitor and DPI moves");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL | dock: %s\n", e.what());
        return 1;
    }
}
