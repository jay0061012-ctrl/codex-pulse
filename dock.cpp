#include "dock.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace pulse {
namespace {

// Match the old layout's midpoint-to-even rounding. The selector spacing
// itself uses a different rule (away from zero) in LastCenter.
int px(double value) { return static_cast<int>(std::nearbyint(value)); }
int ceilPx(double value) { return static_cast<int>(std::ceil(value)); }
int luma(std::uint32_t rgb) {
    return static_cast<int>(((rgb & 255) + ((rgb >> 8) & 255) * 2 + ((rgb >> 16) & 255)) / 4);
}
bool neutral(std::uint32_t rgb) {
    int g = (rgb >> 8) & 255;
    return std::abs(g - static_cast<int>(rgb & 255)) < 13 &&
           std::abs(g - static_cast<int>((rgb >> 16) & 255)) < 13;
}

std::string_view trim(std::string_view v) {
    auto start = v.find_first_not_of(" \t\r\n");
    return start == v.npos ? std::string_view{} : v.substr(start, v.find_last_not_of(" \t\r\n") - start + 1);
}

// Read one setting without retaining any unrelated configuration.
struct UsageReader {
    bool desktop{};
    std::optional<bool> value;
    void Line(std::string_view line) {
        if (line.substr(0, 3) == "\xef\xbb\xbf") line.remove_prefix(3);
        line = trim(line.substr(0, line.find('#')));
        if (line.empty()) return;
        if (line.front() == '[') {
            desktop = line == "[desktop]";
            return;
        }
        auto eq = line.find('=');
        if (eq == line.npos) return;
        auto key = trim(line.substr(0, eq));
        if (!(desktop && key == "show-context-window-usage") && key != "desktop.show-context-window-usage") return;
        auto setting = trim(line.substr(eq + 1));
        if (setting.size() == 4 && _strnicmp(setting.data(), "true", 4) == 0) value = true;
        if (setting.size() == 5 && _strnicmp(setting.data(), "false", 5) == 0) value = false;
    }
    void Feed(std::string_view bytes, std::string& pending) {
        while (!bytes.empty() && !value) {
            const auto end = bytes.find_first_of("\r\n");
            if (end == bytes.npos) {
                pending.append(bytes);
                break;
            }
            if (pending.empty()) Line(bytes.substr(0, end));
            else {
                pending.append(bytes.substr(0, end));
                Line(pending);
                pending.clear();
            }
            bytes.remove_prefix(end + 1);
        }
    }
};

bool fileState(const std::wstring& path, std::uint64_t& stamp, std::uint64_t& size) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return false;
    stamp = (static_cast<std::uint64_t>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
    size = (static_cast<std::uint64_t>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    return size > 0 && !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

struct ConfigFile {
    HANDLE handle;
    ~ConfigFile() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};

} // namespace

ContextOption::ContextOption(const std::wstring& home) : file_(home) {
    if (!file_.empty() && file_.back() != L'\\' && file_.back() != L'/') file_ += L'\\';
    file_ += L"config.toml";
}

std::optional<bool> ContextOption::Parse(std::string_view utf8) {
    UsageReader reader;
    std::string pending;
    reader.Feed(utf8, pending);
    if (!reader.value) reader.Line(pending);
    return reader.value;
}

std::optional<bool> ContextOption::Read() {
    std::uint64_t stamp{}, size{};
    if (!fileState(file_, stamp, size) || (stamp == stamp_ && size == size_)) return last_;
    ConfigFile file{CreateFileW(file_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) return last_;
    UsageReader reader;
    std::array<char, 4096> chunk;
    std::string pending;
    for (;;) {
        DWORD n{};
        if (!ReadFile(file.handle, chunk.data(), static_cast<DWORD>(chunk.size()), &n, nullptr)) return last_;
        if (!n) { reader.Line(pending); break; }
        reader.Feed({chunk.data(), n}, pending);
        if (reader.value) break;
    }
    // A config rewrite or replacement may race this read. Retain the
    // last good result and retry on a later poll if the file changed.
    std::uint64_t currentStamp{}, currentSize{};
    if (fileState(file_, currentStamp, currentSize) && currentStamp == stamp && currentSize == size) {
        last_ = reader.value;
        stamp_ = stamp;
        size_ = size;
    }
    return last_;
}

bool Dock::PopupSize(int width, int height, double dpi) {
    return width >= 10*dpi && height >= 4*dpi && height <= 200*dpi && width <= 960*dpi;
}

int Dock::LastCenter(int modelLeft, double scale, bool native) {
    // Leave room for the host ring if visible.
    return modelLeft - static_cast<int>(std::round((native ? 47 : 21)*scale));
}

bool Dock::UnsafeAfterLayout(const Dock& old, double dpi) const {
    if (MeasuredRight <= MeasuredLeft || (!old.Picker && !old.LastIcon)) return false;
    if (std::abs(MeasuredRight - old.ComposerRight) > 8*dpi || std::abs(MeasuredLeft - old.Left) > 8*dpi) return true;
    int pitch = std::clamp((old.Available(dpi) - 2) / 4, 16, 26);
    return old.LastIcon - (3.5*pitch + 1)*dpi < MeasuredLeft - 1 ||
           old.LastIcon + 14*dpi > MeasuredRight - 70*dpi;
}

void Dock::CopyGeometry(const Dock& source) {
    Left = source.Left;
    Right = source.Right;
    Center = source.Center;
    Picker = source.Picker;
    NativeRing = source.NativeRing;
    Scale = source.Scale;
    ModelMid = source.ModelMid;
    LastIcon = source.LastIcon;
    ComposerRight = source.ComposerRight;
    composerShade_ = source.composerShade_;
}

int Dock::Available(double dpi) const {
    if (!(dpi > 0)) return 0;
    if (!Picker && !LastIcon) return static_cast<int>((Right - Left) / dpi);
    int pitch = static_cast<int>(std::floor(((LastIcon - Left)/dpi - 1) / 3.5));
    return pitch < 8 ? 0 : 4*std::min(pitch, 26) + 2;
}

int Dock::StripX(int width, int pitch, double dpi) const {
    if (!Picker && !LastIcon) return Right - width;
    return px(LastIcon - width*0.5 - 1.5*pitch*dpi);
}

void Dock::Reframe(RECT from, RECT to, double ratio) {
    if (from.right <= from.left || from.bottom <= from.top || to.right <= to.left || to.bottom <= to.top) return;
    auto x = to.left + px((Picker - from.left) * static_cast<double>(to.right - to.left) / (from.right - from.left));
    auto y = to.bottom - px((from.bottom - ModelMid)*ratio);
    x = std::min(to.right - 1, std::max(to.left + 1, x));
    y = std::min(to.bottom - 1, std::max(to.top + 1, y));
    Left = x + px((Left - Picker)*ratio);
    Right = x + px((Right - Picker)*ratio);
    LastIcon = x + px((LastIcon - Picker)*ratio);
    ComposerRight = x + px((ComposerRight - Picker)*ratio);
    Center = y + px((Center - ModelMid)*ratio);
    Picker = x;
    ModelMid = y;
    Scale *= ratio;
}

void Dock::Reset() {
    previousPicker_ = composerShade_ = -1;
    Picker = LastIcon = ModelMid = 0;
    NativeRing = false;
}

bool SelectorMotion::Accept(const Dock* prior, const Dock& next, bool frameChanged, double dpi, std::int64_t now) {
    if (!prior || frameChanged || std::abs(prior->ModelMid - next.ModelMid) < 100*dpi) {
        Reset();
        return true;
    }
    if (since_ < 0 || now < since_ || now - since_ > 300 ||
        std::abs(next.Picker - x_) > 4*dpi || std::abs(next.ModelMid - y_) > 4*dpi) {
        x_ = next.Picker;
        y_ = next.ModelMid;
        since_ = now;
        return false;
    }
    if (now - since_ < ConfirmMs) return false;
    Reset();
    return true;
}

bool DockFilter::Near(const Dock& a, const Dock& b, double dpi) {
    const int tolerance = ceilPx(1.5*dpi);
    return a.NativeRing == b.NativeRing && std::abs(a.LastIcon - b.LastIcon) <= tolerance &&
           std::abs(a.ModelMid - b.ModelMid) <= tolerance && std::abs(a.ComposerRight - b.ComposerRight) <= tolerance &&
           std::abs(a.Left - b.Left) <= tolerance && std::abs(a.Available(dpi) - b.Available(dpi)) <= 4;
}

bool DockFilter::Observe(Dock& live, Dock& probe, bool found, bool aligned, bool blocked, double dpi, std::int64_t ms) {
    blocked |= probe.Obscured;
    if (found && !blocked && ms >= holdUntil_ && probe.MeasuredRight > probe.MeasuredLeft &&
        (!aligned || probe.UnsafeAfterLayout(live, dpi))) {
        live.CopyGeometry(probe);
        Clear();
        return true;
    }
    if (found && aligned && std::abs(probe.Center - live.Center) <= 1 &&
        std::abs(probe.ComposerRight - live.ComposerRight) <= 2) probe.ModelMid = live.ModelMid;
    return Update(live, found ? &probe : nullptr, aligned, blocked, dpi, ms);
}

bool DockFilter::Update(Dock& live, const Dock* sample, bool aligned, bool blocked, double dpi, std::int64_t ms) {
    if (blocked) {
        Clear();
        holdUntil_ = ms + 420;
        return aligned;
    }
    if (ms < holdUntil_) return aligned;
    if (!sample) { waiting_ = false; return aligned; }
    if (aligned && Near(live, *sample, dpi)) { waiting_ = false; return true; }
    if (!waiting_ || !Near(pending_, *sample, dpi)) {
        pending_.CopyGeometry(*sample);
        waiting_ = true;
        return aligned;
    }
    live.CopyGeometry(*sample);
    Clear();
    return true;
}

int DockPixels::At(int x, int y) const {
    if (x < 0 || x >= width_ || y < 0 || y >= height_) return -1;
    return luma(data_[static_cast<std::size_t>(y)*width_ + x]);
}

// A wide candidate panel can cover the picker and the baseline used by
// Covered(). Look for both the old surface and a contrasting flat block.
bool DockPixels::SplitBackground(const Dock& old, int ox, int oy) const {
    if (old.composerShade_ < 0 || old.Scale <= 0) return false;
    const double s = old.Scale;
    const int y = old.ModelMid - oy + px(15*s);
    if (y < 0 || y >= height_) return false;
    const int first = std::max(0, old.Left - ox - px(92*s));
    const int end = std::min(width_, old.ComposerRight - ox - px(20*s));
    const int step = std::max(1, px(s));
    int plain = 0, contrast = 0;
    bool surface = false, popup = false;
    for (int x = first; x < end; x += step) {
        int delta = std::abs(At(x, y) - old.composerShade_);
        plain = delta <= 8 ? plain + step : 0;
        contrast = delta > 48 ? contrast + step : 0;
        if (plain >= 16*s) surface = true;
        if (contrast >= 32*s) popup = true;
        if (surface && popup) return true;
    }
    return false;
}

bool DockPixels::Covered(int picker, int mid, double s) const {
    const int reach = px(96*s), span = px(45*s);
    const int baseline = At(picker, mid + px(14*s));
    if (baseline < 0) return false;
    for (int dy = -8; dy <= 6; dy += 2) {
        const int y = mid + px(dy*s);
        int run = 0;
        for (int x = picker - reach; x < picker + span; x += 2) {
            const int value = At(x, y);
            if (value >= 0 && std::abs(value - baseline) > 48) {
                run += 2;
                if (run >= 24*s) return true;
            } else run = 0;
        }
    }
    return false;
}

bool DockPixels::HasCross(int x, int y, double s, int base) const {
    const int a = px(4.2*s), b = px(3.3*s), edge = px(7.7*s);
    const int delta = base < 125 ? 1 : -1;
    if ((At(x, y) - base)*delta < 76) return false;
    for (int i : {1, -1}) {
        if ((At(x + i*a, y) - base)*delta < 48 || (At(x, y + i*a) - base)*delta < 48 ||
            std::abs(At(x + i*b, y - b) - base) > 10 || std::abs(At(x + i*b, y + b) - base) > 10 ||
            std::abs(At(x + i*edge, y) - base) > 26 || std::abs(At(x, y + i*edge) - base) > 26) return false;
    }
    return true;
}

// Only the contrast and spacing of a label matter; no text is extracted.
int DockPixels::PickerEdge(int right, int safeLeft, int y, int shade, double s) const {
    int stop = std::max(safeLeft, static_cast<int>(right - 355*s));
    int top = std::max(0, y - static_cast<int>(4*s));
    int bottom = std::min(height_ - 1, y + static_cast<int>(5*s));
    int first = 0, last = 0, hits = 0, shortLabel = 0;
    const int threshold = std::max(1, static_cast<int>(s*0.55));
    for (int x = right - static_cast<int>(78*s); x >= stop; --x) {
        if (last > 0 && last - x > 9*s) {
            if (first - last >= 32*s && hits > 8*s) return last;
            if (!shortLabel && first - last >= 14*s && hits > 4*s) shortLabel = last;
            first = last = hits = 0;
        }
        if (x < 0 || x >= width_) continue;
        int count = 0;
        for (int j = top; j <= bottom; ++j) {
            auto color = data_[static_cast<std::size_t>(j)*width_ + x];
            if (neutral(color) && std::abs(luma(color) - shade) > 114 && ++count >= threshold) break;
        }
        if (count < threshold) continue;
        if (!first) first = x;
        last = x;
        ++hits;
    }
    return first - last >= 32*s && hits > 8*s ? last : shortLabel;
}

int DockPixels::RingCenter(int picker, int y, int shade, double s) const {
    // Only the left arc is reliable while our own last icon is moving.
    struct SamplePoint { int ax, ay, ox, oy, ix, iy; };
    std::array<SamplePoint, 9> arc{};
    for (int j = -4; j <= 4; ++j) {
        double dx = -s*std::cos(j*0.24), dy = s*std::sin(j*0.24);
        arc[j+4] = {px(5*dx), px(5*dy), px(7.5*dx), px(7.5*dy), px(2.6*dx), px(2.6*dy)};
    }
    int best = 0, bestScore = 0;
    int dy = ceilPx(s), end = px(25*s);
    for (int dx = px(18*s); dx <= end; ++dx) {
        int cx = picker - dx;
        for (int cy = y - dy; cy <= y + dy; ++cy) {
            int score = 0;
            for (const auto& p : arc) {
                int value = At(cx + p.ax, cy + p.ay);
                if (value < 0 || std::abs(At(cx + p.ox, cy + p.oy) - shade) > 7 || std::abs(value - shade) < 9) continue;
                score += 2;
                if (std::abs(At(cx + p.ix, cy + p.iy) - shade) < 7) ++score;
                if (std::abs(value - shade) < 45) ++score;
            }
            if (score > bestScore) { best = cx; bestScore = score; }
        }
    }
    return bestScore >= 22 ? best : 0;
}

int DockPixels::ModelLine(int x, int y, int shade, double s) const {
    const int radius = ceilPx(9*s), stop = std::min(width_, x + px(60*s));
    const int threshold = std::max(2, px(1.5*s));
    int lo = height_, hi = -1;
    for (int j = std::max(0, y - radius); j <= std::min(height_ - 1, y + radius); ++j) {
        int n = 0;
        for (int i = std::max(0, x); i < stop; ++i) {
            auto v = data_[static_cast<std::size_t>(j)*width_ + i];
            if (neutral(v) && std::abs(luma(v) - shade) > 110 && ++n >= threshold) break;
        }
        if (n < threshold) continue;
        lo = std::min(lo, j);
        hi = j;
    }
    if (hi - lo + 1 < 6*s || hi - lo + 1 > 15*s) return y + px(s);
    return (lo + hi + 1) / 2;
}

bool DockPixels::Find(Dock& probe, double dpi) const {
    const int minWidth = static_cast<int>(242*dpi);
    const int skip = std::max(1, static_cast<int>(dpi));
    const int edgeSpan = ceilPx(3.5*dpi);
    const int radius = ceilPx(7*dpi);
    for (int y = height_ - 2; y > 30*dpi; --y) {
        const auto* row = data_ + static_cast<std::size_t>(y)*width_;
        for (int x = 0; x < width_ - minWidth;) {
            const auto color = row[x];
            const int shade = luma(color);
            if (!((shade >= 31 && shade <= 92) || shade >= 216) || !neutral(color)) {
                x += skip;
                continue;
            }
            const int a = x++;
            while (x < width_ && row[x] == color) ++x;
            const int b = x;
            if (b - a < minWidth || b - a > 1150*dpi || a < 1 || b >= width_) continue;
            const int mid = (a + b) / 2;
            if (std::abs(At(mid, y - 2) - shade) > 3) continue;
            // The straight part of the lower edge is directly below the
            // plus and send buttons. Demand contrast below that edge.
            bool under = false;
            for (int t = 1; t <= edgeSpan && y + t < height_; ++t) {
                if (std::abs(At(mid, y+t) - shade) > 8 &&
                    std::abs(At(mid - static_cast<int>(32*dpi), y+t) - shade) > 8) {
                    under = true;
                    break;
                }
            }
            if (!under) continue;
            int edge = y;
            while (edge + 1 < height_ && edge + 1 < y + 6*dpi && std::abs(At(mid, edge + 1) - shade) <= 4) ++edge;
            const int y0 = edge - px(20.6*dpi);
            const int start = std::max(0, a - static_cast<int>(6*dpi));
            const int end = std::min(width_, a + static_cast<int>(16*dpi));
            for (int offset = 0; offset <= 2*radius; ++offset) {
                // Search the centre first, then alternate above/below it.
                int cy = y0 + (offset % 2 ? (offset + 1) / 2 : -offset / 2);
                double s = (edge - cy) / 21.2;
                if (s < dpi*0.72 || s > dpi*1.29) continue;
                for (int cx = start; cx < end; ++cx) {
                    if (!HasCross(cx, cy, s, shade)) continue;
                    int x0 = cx, x1 = cx, y1 = cy, y2 = cy;
                    while (x0 > 0 && x0 > cx - 10*dpi && std::abs(At(x0-1, cy) - shade) > 50) --x0;
                    while (x1 < width_ - 1 && x1 < cx + 10*dpi && std::abs(At(x1+1, cy) - shade) > 50) ++x1;
                    while (y1 > 0 && y1 > cy - 10*dpi && std::abs(At(cx, y1-1) - shade) > 50) --y1;
                    while (y2 < height_ - 1 && y2 < cy + 10*dpi && std::abs(At(cx, y2+1) - shade) > 50) ++y2;
                    const double actual = (x1 - x0 + y2 - y1 + 2) / 24.0;
                    if (actual < s*0.80 || actual > s*1.25) continue;
                    const int plus = (x0 + x1 + 1) / 2, center = (y1 + y2 + 1) / 2;
                    double scale = (edge - center) / 21.2;
                    if (std::abs(scale - dpi) < 0.075*dpi) scale = dpi;
                    const int right = a + b - plus + px(22*scale);
                    const int left = plus - px(22*scale);
                    if (left < -2 || right > width_ + 2 || right - left < 300*scale) continue;
                    // A compact pill has the same lower edge and '+' as a
                    // full composer. Check its empty left inset above the
                    // button row before treating any other glyph as a label.
                    const int inset = plus - px(14*scale);
                    int above = 0;
                    for (int dy : {29, 32, 35}) {
                        const int value = At(inset, center - px(dy*scale));
                        if (value >= 0 && std::abs(value - shade) <= 8) ++above;
                    }
                    if (above < 2) continue;
                    // Exclude the permission selector and microphone/send.
                    const int safeLeft = plus + px(92*scale);
                    probe.MeasuredLeft = safeLeft;
                    probe.MeasuredRight = right;
                    const int picker = PickerEdge(right, safeLeft, center, shade, scale);
                    if (picker <= 0) continue;
                    const bool native = probe.ShowUsage ? *probe.ShowUsage :
                        ((probe.previousPicker_ != picker || probe.NativeRing) && RingCenter(picker, center, shade, scale) > 0);
                    const int lastIcon = Dock::LastCenter(picker, scale, native);
                    if (lastIcon - safeLeft < 28*dpi) continue;
                    probe.Left = safeLeft;
                    probe.Right = lastIcon + px(14*dpi);
                    probe.NativeRing = native;
                    probe.Center = center;
                    probe.Scale = scale;
                    probe.Picker = probe.previousPicker_ = picker;
                    probe.ComposerRight = right;
                    probe.composerShade_ = shade;
                    probe.LastIcon = lastIcon;
                    probe.ModelMid = ModelLine(picker, center, shade, scale);
                    return true;
                }
            }
        }
    }
    return false;
}

bool Dock::Match(const std::uint32_t* bgra, int width, int height, double dpi,
                 const Dock* previous, int ox, int oy) {
    MeasuredLeft = MeasuredRight = 0;
    Obscured = false;
    if (!bgra || width <= 0 || height <= 0 || !(dpi > 0) || width < 242*dpi || height < 31*dpi) return false;
    const DockPixels image(bgra, width, height);
    bool found = image.Find(*this, dpi);
    if (MeasuredRight > 0) {
        MeasuredLeft += ox;
        MeasuredRight += ox;
    }
    if (previous && (!found || MeasuredRight < previous->ComposerRight - 8*dpi) &&
        (MeasuredRight <= MeasuredLeft || std::abs(MeasuredLeft - previous->Left) <= 8*dpi) &&
        image.SplitBackground(*previous, ox, oy)) {
        Obscured = true;
    } else if (previous && (!found || std::abs(ComposerRight + ox - previous->ComposerRight) <= 2) &&
               image.Covered(previous->Picker - ox, previous->ModelMid - oy, dpi)) {
        Obscured = true;
    } else if (found && image.Covered(Picker, ModelMid, Scale)) {
        Obscured = true;
    }
    return found && !Obscured;
}

bool Dock::Locate(int left, int top, int width, int height, double dpi, const Dock* previous) {
    Obscured = false;
    MeasuredLeft = MeasuredRight = 0;
    if (!(dpi > 0) || width < 340*dpi || height < 65*dpi) return false;
    const int band = std::min(height, ceilPx(157*dpi));
    const auto bytes = static_cast<std::size_t>(width)*band*sizeof(std::uint32_t);
    if (bytes > std::numeric_limits<DWORD>::max()) return false;
    const int y = top + height - band;
    BITMAPINFO bih{};
    bih.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bih.bmiHeader.biWidth = width;
    bih.bmiHeader.biHeight = -band;
    bih.bmiHeader.biPlanes = 1;
    bih.bmiHeader.biBitCount = 32;
    bih.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    HDC dc = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP bitmap = dc ? CreateDIBSection(screen, &bih, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    bool found = false;
    if (bitmap && bits) {
        HGDIOBJ before = SelectObject(dc, bitmap);
        if (before && before != HGDI_ERROR) {
            // One temporary, top-down band. Match reads the DIB directly
            // after GDI has completed the copy.
            if (BitBlt(dc, 0, 0, width, band, screen, left, y, SRCCOPY) && GdiFlush()) {
                found = Match(static_cast<const std::uint32_t*>(bits), width, band, dpi, previous, left, y);
            }
            SecureZeroMemory(bits, bytes);
            SelectObject(dc, before);
        }
    }
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);
    ReleaseDC(nullptr, screen);
    if (found) {
        Left += left;
        Right += left;
        ComposerRight += left;
        Center += y;
        ModelMid += y;
        Picker += left;
        LastIcon += left;
    }
    return found;
}

} // namespace pulse
