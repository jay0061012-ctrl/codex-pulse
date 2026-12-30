#include "../tracker.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace pulse;

void Check(bool valid, const char* reason) {
    if (!valid) throw std::runtime_error(reason);
}

void ComposerTests() {
    ComposerPresence signal;
    Check(!signal.Visible, "composer must be verified before showing");
    Check(signal.Observe(true, 20, 0) && signal.Visible, "composer not found");
    Check(!signal.Observe(false, 19, 10) && signal.Visible, "transient layout gap");
    Check(!signal.Observe(true, 10, 100) && signal.Visible, "transient prompt");
    Check(!signal.Observe(false, 0, 2500) && signal.Visible, "incomplete control list");
    Check(!signal.Observe(false, 25, 2550), "single observation hid the strip");
    Check(!signal.Observe(false, 25, 2669), "premature confirmation");
    Check(signal.Observe(false, 26, 2670) && !signal.Visible, "missed settings transition");
    Check(signal.Observe(true, 12, 2710) && signal.Visible, "return to chat");
    Check(!signal.Observe(false, 6, 3000) && !signal.Observe(false, 2, 3200) &&
          !signal.Observe(false, 6, 3300) && signal.Visible, "incomplete scan carried a vote");
}

void GeometryTests() {
    for (double dpi : {1.0, 1.25, 1.5, 2.0, 2.5, 3.0}) {
        const auto px = [=](double x) { return static_cast<LONG>(std::nearbyint(x * dpi)); };
        for (int origin : {-1600, 0, 1920}) {
            const RECT row{px(origin + 100), px(350), px(origin + 910), px(450)};
            const RECT model{px(origin + 610), px(400), px(origin + 778), px(428)};
            const RECT button{px(origin + 140), px(400), px(origin + 228), px(428)};
            for (bool native : {false, true}) {
                auto d = ModelTracker::Measure(model, row, &button, dpi, native);
                Check(d && d->Scale == dpi && d->NativeRing == native, "scale or ring mismatch");
                Check(d->Left == button.right && d->ComposerRight == row.right, "permission slot");
                Check(d->Picker == model.left + px(9.6) && d->Center == px(414) &&
                      d->ModelMid == d->Center + px(.8), "selector glyph alignment");
                Check(std::abs(d->Picker - d->LastIcon - (native ? 47 : 21) * dpi) <= .51,
                      "native context ring spacing");
                auto fallback = ModelTracker::Measure(model, row, nullptr, dpi, native);
                // At 125% the half-pixel tie rounds relative to the screen origin.
                Check(fallback && fallback->Left == std::nearbyint(row.left + 114 * dpi),
                      "missing permission button");
                RECT adjacent = button;
                adjacent.top -= px(4);
                auto other = ModelTracker::Measure(model, row, &adjacent, dpi, native);
                Check(other && other->Left == fallback->Left, "button in adjacent row");
                RECT shortButton = button;
                InflateRect(&shortButton, 0, -px(4));
                auto centered = ModelTracker::Measure(model, row, &shortButton, dpi, native);
                Check(centered && centered->Left == button.right, "short button on same centre line ignored");
                adjacent = button;
                adjacent.right = model.left + 2;
                other = ModelTracker::Measure(model, row, &adjacent, dpi, native);
                Check(other && other->Left == fallback->Left, "overlapping button");
            }
        }
    }
    // A desktop page zoom changes the rendered button height independently
    // from the monitor DPI. Small rounding deltas snap to the monitor scale.
    const RECT row{100, 600, 1800, 960};
    auto zoom = ModelTracker::Measure({900, 825, 1140, 881}, row, nullptr, 2.5, false);
    Check(zoom && zoom->Scale == 2.0 && zoom->Picker == 919 && zoom->LastIcon == 877 &&
          zoom->Right == 912, "zoomed composer geometry");
    auto snapped = ModelTracker::Measure({900, 825, 1140, 894}, row, nullptr, 2.5, false);
    Check(snapped && snapped->Scale == 2.5, "fractional row height");
    auto narrow = ModelTracker::Measure({900, 825, 930, 895}, row, nullptr, 2.5, false);
    Check(narrow && narrow->Picker == 911, "compact picker padding");
    Check(!ModelTracker::Measure({}, row, nullptr, 2.5, false) &&
          !ModelTracker::Measure({910, 803, 920, 873}, row, nullptr, 2.5, false) &&
          !ModelTracker::Measure({910, 803, 1170, 825}, row, nullptr, 2.5, false) &&
          !ModelTracker::Measure({910, 803, 1170, 950}, row, nullptr, 2.5, false) &&
          !ModelTracker::Measure({910, 300, 1170, 370}, row, nullptr, 2.5, false) &&
          !ModelTracker::Measure({910, 803, 1170, 873}, {900,800,1170,930}, nullptr, 2.5, false),
          "invalid UIA bounds passed validation");
}

void InlineLayoutTests() {
    // Compact prompt at 250%. Using only the buttons puts all four icons
    // over the editor, even when the right-hand control is a settings icon.
    const ComposerLayout compact{{54,49,1455,161},{159,70,1175,140},{1185,70,1255,140}};
    auto old = ModelTracker::Measure(compact.picker,compact.body,nullptr,2.5,false);
    Check(old && old->Available(2.5)==106, "compact regression fixture lost its false gap");
    Check(!compact.Place(*old,2.5), "toolbar on editable line");
    auto noEdit=compact; noEdit.editor={};
    Check(!noEdit.Place(*old,2.5), "missing edit exposed a compact control");
    auto noButton=compact; noButton.picker={};
    Check(!noButton.CanProbe(2.5) && !noButton.Place(*old,2.5), "compact pixel fallback");
    Check(!ComposerLayout{}.Place(*old,2.5), "saved dock without a fresh tree");

    for (double dpi : {1.,1.25,1.5,2.,2.5,3.}) {
        auto px=[=](double x){return LONG(std::nearbyint(x*dpi));};
        for(int left:{-1600,0,1920})for(bool native:{false,true}){
            ComposerLayout normal{{px(left),px(300),px(left+736),px(398)},
                {px(left+12),px(314),px(left+724),px(354)},
                {px(left+532),px(362),px(left+656),px(390)}};
            RECT access{px(left+36),px(362),px(left+114),px(390)};
            auto d=ModelTracker::Measure(normal.picker,normal.body,&access,dpi,native);
            Check(bool(d),"normal selector");
            auto slot=normal.Place(*d,dpi);
            Check(slot && slot->pitch==26 && slot->bounds.top>=normal.editor.bottom &&
                slot->bounds.right<=normal.picker.left && slot->bounds.left>=access.right,
                "normal toolbar no longer fits");
            auto sameButton=normal;
            sameButton.editor.bottom=slot->bounds.top+1;
            Check(!sameButton.Place(*d,dpi),"one pixel of edit hit area covered");
            auto overlap=normal;
            overlap.editor={px(left+42),normal.picker.top,normal.picker.left,normal.picker.bottom};
            overlap.body.top=normal.picker.top-px(8);
            auto fallback=normal;fallback.picker={};
            Check(fallback.CanProbe(dpi)&&fallback.Place(*d,dpi),"verified two-row fallback");
            for(int n=0;n<40;++n){
                Check(!overlap.Place(*d,dpi),"selector persisted on editor row");
                auto hidden=overlap;hidden.picker={};
                Check(!hidden.CanProbe(dpi)&&!hidden.Place(*d,dpi),"cached dock reappeared");
                auto restored=normal.Place(*d,dpi);
                Check(restored && EqualRect(&slot->bounds,&restored->bounds),"normal row did not recover");
            }
            auto narrow=*d;narrow.Left=d->LastIcon-px(30);
            auto small=normal.Place(narrow,dpi);
            Check(small&&small->pitch==8&&small->bounds.left>=narrow.Left,"last fitting pitch");
            narrow.Left=d->LastIcon-px(26);
            Check(!narrow.Available(dpi)&&!normal.Place(narrow,dpi),"minimum pitch forced over permission control");
            narrow.Left=d->LastIcon+px(1);
            Check(!narrow.Available(dpi)&&!normal.Place(narrow,dpi),"negative toolbar width");
        }
    }
    std::cout<<"PASS | compact editor, cached anchor, missing picker, minimum gap and 1440 layout switches\n";
}

void SplitComposerTests() {
    ComposerRefresh refresh;
    Check(refresh.Delay(true,true)==250 && refresh.Delay(true,true)==500 &&
          refresh.Delay(true,true)==1000 && refresh.Delay(true,true)==2500 &&
          refresh.Delay(false,true)==6500 && refresh.Delay(true,false)==2500 &&
          refresh.Delay(true,true)==250,"failed to retry or back off incomplete split discovery");
    // Measured at 250%. Both composers end on the same scanline. The
    // provider can return the narrow tab first, regardless of focus.
    const ComposerLayout main{{871,1755,2712,2000},{901,1790,2682,1890},{2150,1910,2500,1980}};
    const ComposerLayout side{{2974,1755,3800,2000},{3004,1790,3770,1890},{3246,1910,3600,1980}};
    const RECT permission{3064,1910,3134,1980};
    const auto empty=[](const RECT& r){return IsRectEmpty(&r)!=FALSE;};
    for (int offset : {-9,0,12}) {
        RECT tab=side.body;
        OffsetRect(&tab,0,offset);
        Check(ComposerColumns({main.body,tab})==std::pair{0,1} &&
              ComposerColumns({tab,main.body})==std::pair{1,0},"provider order or lower edge swapped columns");
    }
    Check(ComposerColumns({{},main.body})==std::pair{1,-1} &&
          ComposerColumns({{}})==std::pair{-1,-1},"empty row produced a second column");
    const RECT above{2974,1290,3800,1755};
    Check(ComposerColumns({above,main.body,main.body})==std::pair{1,-1},
          "stacked or duplicate editor mistaken for side tab");
    for(int y:{-500,-246,-245,-244,0,244,245,246,500}){
        auto shifted=side.body;
        OffsetRect(&shifted,0,y);
        Check(ComposerColumns({main.body,shifted},{false,true})==std::pair{0,1}&&
              ComposerColumns({shifted,main.body},{true,false})==std::pair{1,0},
              "identified side chat must not depend on vertical overlap");
    }
    Check(ComposerColumns({side.body},{true})==std::pair{-1,-1}&&
          ComposerColumns({main.body,side.body},{true,true})==std::pair{-1,-1}&&
          ComposerColumns({side.body,main.body,above},{true,false,true})==std::pair{1,-1},
          "transient tab tree promoted a side to main or guessed between two tabs");

    auto left=ModelTracker::Measure(main.picker,main.body,nullptr,2.5,false);
    auto right=ModelTracker::Measure(side.picker,side.body,&permission,2.5,false);
    Check(left && right && right->Left==3134,"split toolbar anchors");
    const auto strip=main.Place(*left,2.5);
    const RECT ring=side.PlaceRing(*right,2.5);
    const RECT expected{3156,1905,3236,1985};
    Check(EqualRect(&ring,&expected) && strip && strip->pitch==26,
          "measured split did not keep full toolbar and one side target");
    // UIA can still be waiting on the old screen position while the native
    // parent has already moved. Project both columns from one source frame.
    const RECT origin{500,80,3910,2140};
    for (int dx : {-4250,-81,0,70,4200}) for (int dy : {-2200,-37,0,183}) {
        ComposerFrame frame{*left,main,{side.body,ring},origin};
        RECT moved=origin, want=strip->bounds, one=ring, tab=side.body, picker=main.picker;
        for (RECT* r : {&moved,&want,&one,&tab,&picker}) OffsetRect(r,dx,dy);
        Check(frame.At(moved) && frame.At(moved),"pure client move rejected");
        auto placed=frame.layout.Place(frame.geometry,2.5);
        Check(placed && EqualRect(&placed->bounds,&want) && EqualRect(&frame.layout.picker,&picker) &&
              EqualRect(&frame.side.body,&tab) && EqualRect(&frame.side.bounds,&one),
              "translated strip, ring, selector and popup must stay together");
        ++moved.right;
        Check(!frame.At(moved),"resized frame used pre-resize positions");
        --moved.right; --moved.bottom;
        Check(!frame.At(moved)&&!frame.At({}),"invalid client kept hot areas");
        Check(frame.At(origin)&&EqualRect(&frame.side.bounds,&ring),"roundtrip accumulated drift");
    }
    auto compact=[](ComposerLayout row){
        row.body.top=1888;
        row.editor={row.body.left+105,row.picker.top,row.picker.left-10,row.picker.bottom};
        return row;
    };
    const auto shortMain=compact(main),shortSide=compact(side);
    // Left model control disappears while a question is open. The remaining
    // right picker is returned first, and survives the main control's return.
    for (const auto& frame : {main,shortMain,main}) {
        const std::vector<RECT> bodies{side.body,frame.body};
        const auto columns=ComposerColumns(bodies);
        const auto full=frame.Place(*left,2.5);
        const auto single=side.PlaceRing(*right,2.5);
        Check(columns==std::pair{1,0} && bool(full)==(frame.body.top==main.body.top) &&
              (!full || full->bounds.right<=frame.body.right) && EqualRect(&single,&expected),
              "compact-to-full recovery redirected the primary toolbar to the side");
    }
    Check(ComposerColumns({side.body,shortMain.body})==std::pair{1,0} &&
          !shortMain.Place(*left,2.5) && !empty(side.PlaceRing(*right,2.5)),
          "compact main hid or replaced the side toolbar");
    Check(ComposerColumns({shortSide.body,main.body})==std::pair{1,0} &&
          empty(shortSide.PlaceRing(*right,2.5)) && main.Place(*left,2.5),
          "compact side intercepted typing or hid the main toolbar");
    auto missing=side;
    missing.editor={};
    Check(empty(missing.PlaceRing(*right,2.5)),"missing editor retained side target");
    missing=side; missing.picker={};
    Check(empty(missing.PlaceRing(*right,2.5)) && empty(side.PlaceRing(*left,2.5)),
          "missing side selector or stale main dock exposed a ring");

    for (double dpi : {1.,1.25,1.5,2.,2.5,3.}) {
        auto px=[=](double x){return LONG(std::nearbyint(x*dpi));};
        for(int x : {-1600,0,1920}) for(bool native : {false,true}){
            const ComposerLayout tab{{px(x),px(300),px(x+334),px(398)},
                {px(x+12),px(314),px(x+322),px(354)},
                {px(x+124),px(362),px(x+264),px(390)}};
            RECT access{px(x+40),px(362),px(x+72),px(390)};
            auto d=ModelTracker::Measure(tab.picker,tab.body,&access,dpi,native);
            Check(d && d->Left==access.right,"narrow permission anchor");
            const LONG edge=tab.picker.left-(native?LONG(std::ceil(26*dpi)):0);
            const auto target=tab.PlaceRing(*d,dpi);
            Check(!empty(target) && target.left>=access.right && target.right<=edge &&
                  target.top>=tab.editor.bottom && target.bottom<=tab.body.bottom &&
                  target.right-target.left==target.bottom-target.top,
                  "side hit window overlapped editor, permission, native ring or model");
            auto overlap=tab;
            overlap.editor.bottom=target.top+1;
            Check(empty(overlap.PlaceRing(*d,dpi)),"one editable pixel covered by side ring");
            // A single ring fits a smaller gap than the four-chip strip.
            access.right=edge-px(16)-px(2);
            d=ModelTracker::Measure(tab.picker,tab.body,&access,dpi,native);
            Check(d && !tab.Place(*d,dpi) && !empty(tab.PlaceRing(*d,dpi)),
                  "last fitting ring incorrectly required a full toolbar");
            ++access.right;
            d=ModelTracker::Measure(tab.picker,tab.body,&access,dpi,native);
            Check(d && empty(tab.PlaceRing(*d,dpi)),"one pixel too narrow left a side hit window");
        }
    }
    std::cout<<"PASS | split composer order, 250% layout, independent compact prompts and side ring clearance\n";
}

void WorkerTests() {
    Check(ModelTracker::PollDelay(true, true) == 4 && ModelTracker::PollDelay(true, false) == 40 &&
          ModelTracker::PollDelay(false, true) == 200 && ModelTracker::PollDelay(false, false) == 200,
          "unexpected polling intervals");
    // No host or visible window is created. The worker may be idle when
    // signalled, when the request is cleared, and when shutdown begins.
    ModelTracker tracker;
    for (int i = 0; i < 64; ++i) {
        tracker.Wake();
        Check(!tracker.Follow(nullptr, 0, 1, false, false) && !tracker.HasComposer() &&
              !tracker.Selection(nullptr) && !tracker.PickerBounds(nullptr),
              "empty target retained a snapshot");
    }
    tracker.Dispose();
    tracker.Wake();
    tracker.Dispose();
    Check(!tracker.HasComposer() && !tracker.Selection(nullptr) && !tracker.PickerBounds(nullptr),
          "disposed tracker still active");
}
} // namespace

int main() {
    try {
        ComposerTests();
        GeometryTests();
        InlineLayoutTests();
        SplitComposerTests();
        WorkerTests();
        std::cout << "PASS | UIA presence, selector geometry, zoom, six scales, polling and shutdown\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL | " << e.what() << '\n';
        return 1;
    }
}
