#pragma once

#include <windows.h>
#include <cstddef>
#include <functional>
#include <memory>

namespace pulse {

// Only our transparent child is attached to the host. The child's input loop
// never waits for UI rendering, model discovery, or disk access.
class InlineControl final {
public:
    // Called on the child thread. Post to the UI thread and discard messages
    // whose sender no longer matches Handle(). Chip is 1..4 for a valid
    // WM_LBUTTONUP (always 1 for the single side ring) and 0 for
    // WM_MOUSEMOVE and WM_RBUTTONUP.
    using Mouse = std::function<void(HWND sender, UINT message, POINT screen, int chip)>;
    explicit InlineControl(Mouse mouse, bool isolatedTest = false, bool single = false);
    ~InlineControl();
    InlineControl(const InlineControl&) = delete;
    InlineControl& operator=(const InlineControl&) = delete;

    // Tightly packed top-down premultiplied BGRA. The caller can reuse its
    // buffer on return. Bounds are the final screen rectangle in physical
    // pixels. A supplied client rectangle shares the measurement's origin,
    // even if the parent moves again before presentation. stridePx is the
    // distance between icon centres, not row bytes.
    void Present(HWND parent, DWORD pid, RECT screenBounds, double stridePx,
                 double dpi, const void* bgra, std::size_t byteCount, const RECT* client = nullptr);
    void Clear();
    HWND Handle() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace pulse
