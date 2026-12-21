#pragma once

#include <windows.h>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace pulse {

class ContextOption {
public:
    explicit ContextOption(const std::wstring& home);
    static std::optional<bool> Parse(std::string_view utf8);
    std::optional<bool> Read();
private:
    std::wstring file_;
    std::optional<std::uint64_t> stamp_;
    std::optional<bool> last_;
    std::uint64_t size_{};
};

// Geometry uses physical desktop pixels. Scale is the model button's
// measured scale, which can differ from the system DPI after a zoom.
struct Dock {
    int Left{}, Right{}, Center{}, Picker{};
    bool NativeRing{};
    std::optional<bool> ShowUsage;
    double Scale{};
    int ModelMid{}, LastIcon{}, ComposerRight{};
    int MeasuredLeft{}, MeasuredRight{};
    bool Obscured{};

    static bool PopupSize(int width, int height, double dpi);
    static int LastCenter(int modelLeft, double scale, bool native);
    bool UnsafeAfterLayout(const Dock& old, double dpi) const;
    void CopyGeometry(const Dock& source);
    int Available(double dpi) const;
    int StripX(int width, int pitch, double dpi) const;
    void Reframe(RECT from, RECT to, double scaleRatio);
    void Reset();

    // Match leaves icon positions in image coordinates. Locate translates
    // them to the virtual desktop. Neither keeps a copy of the pixel data.
    bool Match(const std::uint32_t* bgra, int width, int height, double dpi,
               const Dock* previous = nullptr, int ox = 0, int oy = 0);
    bool Locate(int left, int top, int width, int height, double dpi,
                const Dock* previous = nullptr);
private:
    friend class DockPixels;
    int composerShade_ = -1;
    int previousPicker_ = -1;
};

// Non-owning view of a top-down 32-bit DIB, also used by synthetic tests.
class DockPixels {
public:
    DockPixels(const std::uint32_t* bgra, int width, int height)
        : data_(bgra), width_(width), height_(height) {}
    int PickerEdge(int right, int safeLeft, int y, int shade, double scale) const;
    int RingCenter(int picker, int y, int shade, double scale) const;
    int ModelLine(int x, int y, int shade, double scale) const;
    bool Covered(int picker, int mid, double scale) const;
private:
    friend struct Dock;
    const std::uint32_t* data_;
    int width_, height_;
    int At(int x, int y) const;
    bool HasCross(int x, int y, double scale, int baseColor) const;
    bool SplitBackground(const Dock& old, int ox, int oy) const;
    bool Find(Dock& probe, double dpi) const;
};

// The UIA producer must confirm a large row jump with an independent read.
class SelectorMotion {
public:
    static constexpr int ConfirmMs = 60;
    void Reset() { since_ = -1; }
    bool Accept(const Dock* prior, const Dock& next, bool frameChanged,
                double dpi, std::int64_t now);
private:
    std::int64_t since_ = -1;
    int x_{}, y_{};
};

class DockFilter {
public:
    bool Waiting() const { return waiting_; }
    void Clear() { waiting_ = false; holdUntil_ = 0; }
    bool Observe(Dock& live, Dock& probe, bool found, bool aligned,
                 bool blocked, double dpi, std::int64_t ms);
    bool Update(Dock& live, const Dock* sample, bool aligned,
                bool blocked, double dpi, std::int64_t ms);
private:
    static bool Near(const Dock& a, const Dock& b, double dpi);
    Dock pending_;
    bool waiting_{};
    std::int64_t holdUntil_{};
};

} // namespace pulse
