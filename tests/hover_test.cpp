#include "../hover.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using pulse::HoverState;
using pulse::ClearStatusBar;

void expect(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
RECT box(LONG x, LONG y, LONG w, LONG h) {
    return {x, y, x + w, y + h};
}
bool encloses(RECT outer, RECT r) {
    return r.left >= outer.left && r.right <= outer.right &&
           r.top >= outer.top && r.bottom <= outer.bottom;
}
bool intersects(RECT a, RECT b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}
bool sameSize(RECT a, RECT b) {
    return a.right - a.left == b.right - b.left && a.bottom - a.top == b.bottom - b.top;
}
LONG pixel(double value) { return static_cast<LONG>(std::nearbyint(value)); }

void timing() {
    HoverState h;
    expect(!h.Tracking() && h.Active() == 0, "hover initial state");
    expect(!h.Update(0,1,false) && h.Tracking() && !h.Update(249,1,false), "premature card");
    expect(h.Update(250,1,false) == 1, "initial dwell");
    expect(h.Update(251,2,false) == 2 && h.Update(252,3,false) == 3, "switch in place");
    expect(h.Update(253,0,false) == 3 && h.Update(367,0,true) == 3 &&
           h.Update(920,0,true) == 3, "stay over card");
    expect(h.Update(1000,0,false) == 3 && h.Update(1119,0,false) == 3 &&
           h.Update(1120,0,false) == 0, "leave after 120 ms");
    expect(h.Update(1349,1,false) == 1, "warm return");
    h.Update(1400,0,false);
    expect(!h.Update(1750,2,false), "350 ms return cutoff");
    h.Reset();
    h.Update(1800,1,false);
    h.Update(1920,2,false);
    expect(!h.Update(2100,2,false) && h.Update(2170,2,false) == 2, "hover changed while waiting");
    h.Reset();
    h.Update(3000,1,false);
    h.Update(3040,0,false);
    expect(!h.Tracking() && !h.Update(4050,0,false), "fast pass");
    h.Reset();
    expect(h.Update(4100,4,false,true) == 4 && h.Update(4101,4,false,true) == 4, "repeat click");
    expect(h.Update(4102,0,true) == 4 && h.Update(4900,0,true) == 4, "clicked card not held");
    h.Update(5000,0,false);
    expect(!h.Update(5120,0,false), "clicked card stuck open");
}

void diagonals() {
    for (int side : {-1,1}) for (int pitch : {8,14,26,28}) {
        HoverState h;
        const RECT strip = box(200 - 2*pitch,184,pitch*4,32);
        const RECT slot = box(200 - pitch,184,pitch,32);
        const RECT card = box(36,side < 0 ? 76 : 224,328,100);
        const POINT origin{200 - pitch/2, 200};
        expect(h.Track(0,origin,strip,pitch,slot,card,2) == 2, "direct click");
        for (int i = 1; i <= 26; ++i) {
            const POINT pt{origin.x + i*2, 200 + i*side};
            expect(h.Track(32*i,pt,strip,pitch,slot,card) == 2, "slow diagonal");
        }
        POINT next{200 + pitch/2,200};
        expect(h.Track(900,next,strip,pitch,slot,card) == 3, "horizontal switch");
        expect(h.Track(901,origin,strip,pitch,slot,card,2) == 2, "explicit switch");
        next.y += side*5;
        expect(h.Track(902,next,strip,pitch,slot,card) == 2 &&
               h.Track(1000,next,strip,pitch,slot,card) == 3, "settle over neighbour");
    }
    // Waveform and database users can cross icons 3 and 4 on the way
    // to Expand. Exercise the opposite half of the strip as well.
    for (int side : {-1,1}) for (int i = 1; i <= 4; ++i) {
        HoverState h;
        const int x = 222 + (i - 1)*26;
        const RECT strip = box(212,484,98,32);
        const RECT slot = box(x - 13,484,26,32);
        const RECT card = box(x - 164,side < 0 ? 176 : 524,328,300);
        expect(h.Track(0,{x,500 - side*8},strip,26,slot,card,i) == i, "diagonal start");
        for (int j = 0; j <= 5; ++j)
            expect(h.Track(16*(j+1),{x + 40 + j*10,500 + side*j*12},strip,26,slot,card) == i,
                   "adjacent icon intercepted click on expand");
    }
}

void changingPitch(double dpi) {
    const RECT wide = box(pixel(212*dpi),pixel(484*dpi),pixel(98*dpi),pixel(32*dpi));
    const RECT narrow = box(pixel(230*dpi),wide.top,pixel(80*dpi),wide.bottom - wide.top);
    for (int i = 1; i <= 4; ++i) {
        const POINT pt{pixel((222+(i-1)*26)*dpi),pixel(500*dpi)};
        expect(HoverState::ChipAt(pt,wide,26*dpi) == i, "original target");
        if (i < 3) expect(HoverState::ChipAt(pt,narrow,20*dpi) != i, "resize regression fixture");
        const RECT slot = box(pixel((230+20*(i-1))*dpi),narrow.top,pixel(20*dpi),narrow.bottom - narrow.top);
        const RECT card = box(slot.left - 100,pixel(100*dpi),pixel(328*dpi),pixel(300*dpi));
        HoverState h;
        expect(h.Track(0,pt,narrow,20*dpi,slot,card,i) == i &&
               h.Track(500,pt,narrow,20*dpi,slot,card) == i, "stationary pointer changed target");
        const POINT jitter{pt.x + pixel(2.4*dpi), pt.y - pixel(2.4*dpi)};
        expect(HoverState::Clicked(i,i,pt,jitter,dpi), "slight diagonal motion rejected");
        const POINT moved{pixel(300*dpi),pt.y};
        expect(h.Track(501,moved,narrow,20*dpi,slot,card) == 4, "lock persisted after movement");
        h.Reset();
        expect(!h.Track(600,pt,narrow,20*dpi,{},{}), "reset retained old target");
    }
}

void geometry() {
    int count = 0;
    for (double dpi : {1.,1.25,1.5,2.,2.5,3.}) {
        changingPitch(dpi);
        const RECT area = box(-1920,50,pixel(1240*dpi),pixel(800*dpi));
        for (int pitch : {8,14,26,28}) {
            const LONG width = pixel(std::min(pitch*4 + 2,pitch*3 + 20)*dpi);
            const RECT strip = box(area.left + 12,100,width,pixel(32*dpi));
            for (int id = 1; id <= 4; ++id) {
                const POINT pt{strip.left + pixel(width*.5 + (id-2.5)*pitch*dpi),strip.top + 3};
                expect(HoverState::ChipAt(pt,strip,pitch*dpi) == id, "scaled target");
                expect(HoverState::Clicked(id,id,pt,pt,dpi) &&
                       !HoverState::Clicked(id,0,pt,pt,dpi), "release target");
                expect(!HoverState::Clicked(id,id,pt,{pt.x + pixel(4*dpi),pt.y},dpi),
                       "drag became click");
            }
            expect(HoverState::ChipAt({strip.right,strip.top},strip,pitch*dpi) == 0, "outside strip");
        }
        for (int x : {12,424,1100}) for (int y : {38,190,736}) {
            const RECT slot = box(area.left + static_cast<LONG>(x*dpi),area.top + static_cast<LONG>(y*dpi),
                                  pixel(76*dpi),pixel(32*dpi));
            const RECT card = HoverState::Place(slot,area,pixel(320*dpi),pixel(292*dpi),dpi);
            expect(encloses(area,card) && !intersects(slot,card), "card extends off monitor");
            const LONG midX = slot.left + (slot.right - slot.left)/2;
            const LONG a = card.top < slot.top ? slot.top : slot.bottom;
            const LONG b = card.top < slot.top ? card.bottom : card.top;
            const LONG midY = (a+b)/2;
            expect(HoverState::Within({midX,midY},slot,card) &&
                   !HoverState::Within({area.left,midY},slot,card), "gap coverage");
            for (LONG target : {card.left + 24,card.right - 24})
                for (LONG j = 1; j < std::abs(b-a); ++j) {
                    const POINT pt{midX + (target-midX)*j/std::abs(b-a),a + (b>a ? j : -j)};
                    expect(HoverState::Within(pt,slot,card), "diagonal bridge to expand");
                }
            ++count;
        }
    }
    expect(count == 54, "scaled layout count");
}

void statusBarGeometry() {
    RECT screen = box(0,0,3840,2070), panel = box(2925,40,890,1975), bar = box(3110,160,362,64);
    auto fit = ClearStatusBar(panel,bar,screen,2.5,true);
    expect(fit.top >= bar.bottom + 15 && fit.bottom == panel.bottom &&
           fit.left == panel.left && fit.right == panel.right, "top status bar, anchored dashboard");
    auto again = ClearStatusBar(fit,bar,screen,2.5,true);
    expect(again.left == fit.left && again.top == fit.top && sameSize(again,fit), "repeated shift");
    const RECT toast = box(2975,145,820,228);
    fit = ClearStatusBar(toast,bar,screen,2.5,false);
    expect(sameSize(fit,toast) && !intersects(fit,bar) && encloses(screen,fit), "notice changed size");
    bar = box(3110,1900,362,64);
    fit = ClearStatusBar(panel,bar,screen,2.5,true);
    expect(fit.top == panel.top && fit.bottom <= bar.top - 15, "bottom status bar");
    screen = box(-3840,0,3840,2070);
    panel = box(2925 - 3840,40,890,1975);
    bar = box(3110 - 3840,960,362,64);
    fit = ClearStatusBar(panel,bar,screen,2.5,true);
    expect(fit.right <= bar.left - 15 && sameSize(fit,panel) && encloses(screen,fit), "negative monitor");
}
}

namespace pulse {
void testHover() {
    timing();
    diagonals();
    geometry();
    statusBarGeometry();
}
}

int main() {
    try {
        pulse::testHover();
        std::cout << "PASS | hover timing, 54 layouts and bridges, 16 diagonal paths, "
                     "24 pitch changes, status bar avoidance\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL | " << e.what() << '\n';
        return 1;
    }
}
