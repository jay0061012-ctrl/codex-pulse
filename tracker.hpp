#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>
#include "dock.hpp"
#include "routing.hpp"

namespace pulse {

// Only complete UIA scans vote on whether the composer is visible.
struct ComposerPresence {
    bool Visible = false;
    bool Observe(bool present, int visibleButtons, int64_t now);
private:
    int64_t missingSince_ = -1;
};

struct InlineSlot {
    RECT bounds{};
    int pitch{};
};

// The ring and its popup follow the same physical composer. A present body
// with empty bounds is a second column with no safe target at this instant.
struct SideSlot {
    RECT body{}, bounds{};
};

// The optional flags come from the tab ancestors, independent of focus
// and vertical position. Older builds without tab markers use geometry.
std::pair<int,int> ComposerColumns(const std::vector<RECT>& bodies,
                                   const std::vector<bool>& tabs = {});

// A compact composer may stay open for minutes, or be replaced on the next
// frame. Retry an incomplete pair quickly, then return to the normal cadence.
struct ComposerRefresh {
    int retries = 0;
    int Delay(bool active, bool incomplete) {
        if (!incomplete) retries = 0;
        else if (retries < 3) return 250 << retries++;
        return active ? 2500 : 6500;
    }
};

// All three bounds are from the same composer. An empty layout is never
// permission to reuse an older strip, including one restored from disk.
struct ComposerLayout {
    RECT body{}, editor{}, picker{};
    bool CanProbe(double dpi) const;
    std::optional<InlineSlot> Place(const Dock& dock, double dpi) const;
    RECT PlaceRing(const Dock& dock, double dpi) const;
};

// All rectangles in a sample use the same physical screen origin. A move
// preserves client coordinates. A resize requires a new editor measurement.
struct ComposerFrame {
    Dock geometry;
    ComposerLayout layout;
    SideSlot side;
    RECT client{};
    bool At(RECT current);
};

class ModelTracker {
public:
    // One MTA worker owns the entire UIA tree. The UI thread only consumes
    // immutable geometry and selector samples, even when the host is busy.
    explicit ModelTracker(HWND notifyWindow = nullptr, UINT notifyMessage = 0);
    ~ModelTracker();
    ModelTracker(const ModelTracker&) = delete;
    ModelTracker& operator=(const ModelTracker&) = delete;

    void Wake();
    void Dispose();
    std::optional<Dock> Follow(HWND window, DWORD pid, double dpi, bool native, bool active,
                               ComposerLayout* layout = nullptr, SideSlot* side = nullptr,
                               RECT* client = nullptr);
    bool HasComposer() const;
    // Complete button bounds in physical screen pixels, from the accepted UIA sample.
    std::optional<RECT> PickerBounds(HWND window) const;
    std::optional<PickerHistory::Reading> Selection(HWND window,
        std::optional<PickerHistory::Reading>* manual=nullptr) const;

    static constexpr int PollDelay(bool active, bool moving) {
        return active ? (moving ? 4 : 40) : 200;
    }
    static std::optional<Dock> Measure(const RECT& model, const RECT& row, const RECT* access,
                                       double dpi, bool native);
private:
    struct State;
    std::shared_ptr<State> state_;
    std::thread worker_;
};

} // namespace pulse
