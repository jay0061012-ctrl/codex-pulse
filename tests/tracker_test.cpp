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
        WorkerTests();
        std::cout << "PASS | UIA presence, selector geometry, zoom, six scales, polling and shutdown\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL | " << e.what() << '\n';
        return 1;
    }
}
