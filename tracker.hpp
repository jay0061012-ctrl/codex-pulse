#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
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
    std::shared_ptr<const Dock> Follow(HWND window, DWORD pid, double dpi, bool native, bool active);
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
