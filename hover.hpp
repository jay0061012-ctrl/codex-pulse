#pragma once

#include <windows.h>
#include <cstdint>
#include <vector>

namespace pulse {
struct Dock;

// Rectangles and cursor samples are in physical virtual-desktop pixels.
// The caller supplies the monotonic clock, including in replay tests.
class HoverState {
public:
    static constexpr int OpenDelay = 250, LeaveDelay = 120, WarmDelay = 350;
    int Active() const { return active_; }
    bool Tracking() const { return active_ > 0 || waiting_ > 0; }
    static int ChipAt(POINT pt, RECT strip, double stride);
    static bool Clicked(int start, int end, POINT down, POINT up, double dpi);
    void Reset();
    int Track(std::int64_t now, POINT pt, RECT strip, double stride,
              RECT slot, RECT card, int click = 0);
    int Update(std::int64_t now, int item, bool onCard, bool clicked = false);
    static RECT Place(RECT slot, RECT area, int width, int height, double dpi);
    static bool Within(POINT cursor, RECT slot, RECT card);
private:
    int active_ = 0, waiting_ = 0, clickedChip_ = 0;
    std::int64_t due_ = -1, close_ = -1, warm_ = -1, towardsUntil_ = -1;
    POINT previous_{}, clickAt_{};
};

bool IsHost(DWORD processId);
bool InputWindow(HWND hwnd);
bool CandidateOverlaps(const Dock& target, double dpi, HWND host, HWND hwnd, HWND flyHandle);
std::vector<RECT> StatusBars();
RECT ClearStatusBar(RECT panel, RECT bar, RECT screen, double scale, bool scrollable);

} // namespace pulse
