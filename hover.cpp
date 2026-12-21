#include "hover.hpp"
#include "dock.hpp"
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace pulse {
namespace {
bool contains(RECT r, POINT p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}
bool valid(RECT r) {
    return r.left < r.right && r.top < r.bottom;
}
}

int HoverState::ChipAt(POINT pt, RECT strip, double stride) {
    if (!(stride > 0) || !contains(strip, pt)) return 0;
    const double origin = strip.left + (strip.right - strip.left) * .5 - 2 * stride;
    return 1 + static_cast<int>(std::clamp((pt.x - origin) / stride, 0., 3.));
}

bool HoverState::Clicked(int start, int end, POINT down, POINT up, double dpi) {
    return start > 0 && start == end && std::abs(down.x - up.x) < 4 * dpi &&
           std::abs(down.y - up.y) < 4 * dpi;
}

void HoverState::Reset() {
    *this = HoverState{};
}

int HoverState::Track(std::int64_t now, POINT pt, RECT strip, double stride,
                      RECT slot, RECT card, int click) {
    int chip = ChipAt(pt, strip, stride);
    // Preserve the down target after a pitch change under a stationary
    // pointer. Drop the override on movement or a large relocation.
    if (click) {
        clickedChip_ = click;
        clickAt_ = pt;
    } else if (clickedChip_) {
        const LONG h = strip.bottom - strip.top;
        const RECT nearStrip{strip.left - 2*h, strip.top - h/2,
                             strip.right + 2*h, strip.bottom + h/2};
        if (pt.x != clickAt_.x || pt.y != clickAt_.y || !contains(nearStrip, pt))
            clickedChip_ = 0;
    }
    if (clickedChip_) chip = clickedChip_;

    // A diagonal approach to either Expand button can pass over several
    // adjacent icons. An explicit click still switches the card immediately.
    if (!click && active_ && chip && valid(card) && contains(strip, previous_)) {
        const LONG direction = card.bottom <= slot.top ? previous_.y - pt.y : pt.y - previous_.y;
        if (direction < 0) towardsUntil_ = -1;
        else if (direction > 0) towardsUntil_ = now + 90;
        if (now < towardsUntil_) chip = active_;
    } else {
        towardsUntil_ = -1;
    }
    previous_ = pt;
    return Update(now, chip, active_ && Within(pt, slot, card), click != 0);
}

int HoverState::Update(std::int64_t now, int item, bool onCard, bool clicked) {
    if (active_ && close_ >= 0 && now >= close_) {
        active_ = 0;
        close_ = -1;
    }
    if (item > 0) {
        close_ = -1;
        if (clicked || active_ || now < warm_) {
            active_ = item;
            waiting_ = 0;
            warm_ = -1;
        } else if (waiting_ != item) {
            waiting_ = item;
            due_ = now + OpenDelay;
        } else if (now >= due_) {
            active_ = item;
            waiting_ = 0;
            warm_ = -1;
        }
    } else {
        waiting_ = 0;
        if (active_) {
            if (onCard) {
                close_ = warm_ = -1;
            } else if (close_ < 0) {
                close_ = now + LeaveDelay;
                warm_ = now + WarmDelay;
            }
        }
    }
    return active_;
}

RECT HoverState::Place(RECT slot, RECT area, int width, int height, double dpi) {
    const LONG inset = static_cast<LONG>(std::nearbyint(12 * dpi));
    const LONG gap = static_cast<LONG>(std::nearbyint(8 * dpi));
    area.left += inset;
    area.right -= inset;
    area.top += inset;
    area.bottom -= inset;
    const LONG w = std::max(1L, std::min<LONG>(width, area.right - area.left));
    const LONG above = slot.top - area.top - gap, below = area.bottom - slot.bottom - gap;
    const bool up = height <= above || above >= below;
    const LONG h = std::max(1L, std::min<LONG>(height, up ? above : below));
    const LONG center = slot.left + (slot.right - slot.left - w) / 2;
    const LONG x = std::min(area.right - w, std::max(area.left, center));
    const LONG y = up ? slot.top - gap - h : slot.bottom + gap;
    return {x, y, x + w, y + h};
}

bool HoverState::Within(POINT pt, RECT slot, RECT card) {
    if (!valid(card)) return false;
    if (contains(card, pt)) return true;
    // Interpolate the two sides of the gap, reaching the full card width
    // at its edge so a diagonal path works even at minimal icon spacing.
    const bool above = card.bottom <= slot.top;
    const LONG middle = slot.top + (slot.bottom - slot.top) / 2;
    const LONG a = above ? card.bottom : middle, b = above ? middle : card.top;
    if (pt.y < a || pt.y >= b) return false;
    const double t = (above ? b - pt.y : pt.y - a + 1) / static_cast<double>(b - a);
    return pt.x >= slot.left + (card.left - slot.left) * t &&
           pt.x < slot.right + (card.right - slot.right) * t;
}

namespace {
// Process names and the class markers below use ASCII even on localized
// desktops. Do not inspect composition strings or window titles.
void lowerAscii(wchar_t* text, std::size_t length) {
    for (std::size_t i = 0; i < length; ++i)
        if (text[i] >= L'A' && text[i] <= L'Z')
            text[i] = static_cast<wchar_t>(text[i] + (L'a' - L'A'));
}

std::wstring processPath(DWORD pid) {
    if (!pid) return {};
    std::wstring path(MAX_PATH, L'\0');
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    DWORD count = static_cast<DWORD>(path.size());
    const bool ok = QueryFullProcessImageNameW(process, 0, path.data(), &count) != FALSE;
    const bool retry = !ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER;
    CloseHandle(process);
    if (retry) {
        // Reserve the long-path buffer only when the short one wasn't enough.
        path.resize(32768);
        count = static_cast<DWORD>(path.size());
        process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return {};
        const bool read = QueryFullProcessImageNameW(process, 0, path.data(), &count) != FALSE;
        CloseHandle(process);
        if (!read) return {};
    } else if (!ok) return {};
    path.resize(count);
    return path;
}

bool cloaked(HWND hwnd) {
    DWORD flags = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &flags, sizeof(flags))) && flags;
}
}

bool IsHost(DWORD processId) {
    auto path = processPath(processId);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return false;
    auto lower = path;
    lowerAscii(lower.data(), lower.size());
    const auto name = std::wstring_view(lower).substr(slash + 1);
    if (name != L"chatgpt.exe" && name != L"codex.exe") return false;
    if (lower.find(L"openai.codex_") != std::wstring::npos) return true;
    if (name != L"codex.exe") return false;
    path.resize(slash + 1);
    path += L"resources\\app.asar";
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool InputWindow(HWND hwnd) {
    if (!hwnd) return false;
    wchar_t name[128]{};
    const int n = GetClassNameW(hwnd, name, 128);
    lowerAscii(name, n);
    const std::wstring_view cls(name, n);
    if (cls.substr(0, 5) == L"sopy_" || cls == L"ime" || cls == L"weaselpanel") return true;
    if (cls == L"chrome_widgetwin_1") return false;
    for (auto marker : {L"sogou", L"candidate", L"inputmethod", L"imeui", L"msctf"})
        if (cls.find(marker) != std::wstring_view::npos) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    auto path = processPath(pid);
    lowerAscii(path.data(), path.size());
    const auto exe = std::wstring_view(path).substr(path.find_last_of(L"\\/") + 1);
    return exe == L"textinputhost.exe" || exe.substr(0,5) == L"sogou" || exe == L"weaselserver.exe" ||
           exe == L"chsime.exe" || exe == L"ctfmon.exe";
}

bool CandidateOverlaps(const Dock& target, double dpi, HWND host, HWND hwnd, HWND flyHandle) {
    const auto px = [dpi](int n) { return static_cast<LONG>(n * dpi); };
    const LONG y = target.ModelMid, top = y - px(18), bottom = y + px(28);
    LONG left = target.Picker - px(108), right = target.Picker + px(48);
    // An IME can own a popup above the strip but within the host's bounds.
    const LONG step = std::max(6L, px(12));
    for (LONG cy = y - px(8); cy <= y + px(9); cy += std::max(3L, px(8))) {
        for (LONG cx = left; cx <= right; cx += step) {
            HWND root = GetAncestor(WindowFromPoint({cx, cy}), GA_ROOT);
            RECT r;
            if (root && root != host && root != hwnd && root != flyHandle && GetWindowRect(root, &r) &&
                Dock::PopupSize(r.right-r.left, r.bottom-r.top, dpi) && InputWindow(root)) return true;
        }
    }
    left = std::min(left, target.Left - static_cast<LONG>(114 * target.Scale));
    right = std::max<LONG>(right, target.ComposerRight);
    HWND h = GetTopWindow(nullptr);
    for (int i = 0; i < 512 && h && h != host; ++i, h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == hwnd || h == flyHandle || !IsWindowVisible(h) || IsIconic(h)) continue;
        RECT r;
        if (!GetWindowRect(h, &r) || r.bottom <= top || r.top >= bottom ||
            r.left >= right || r.right <= left) continue;
        if (Dock::PopupSize(r.right-r.left, r.bottom-r.top, dpi) && !cloaked(h) && InputWindow(h)) return true;
    }
    return false;
}

std::vector<RECT> StatusBars() {
    // Sogou may host this surface inside the foreground process. The
    // specific class excludes the composition and candidate windows.
    std::vector<RECT> bars;
    HWND hwnd = nullptr;
    for (int i = 0; i < 128; ++i) {
        hwnd = FindWindowExW(nullptr, hwnd, L"SoPY_Status", nullptr);
        if (!hwnd) break;
        RECT r;
        if (IsWindowVisible(hwnd) && !IsIconic(hwnd) && GetWindowRect(hwnd, &r) && valid(r) && !cloaked(hwnd))
            bars.push_back(r);
    }
    return bars;
}

RECT ClearStatusBar(RECT panel, RECT bar, RECT screen, double scale, bool scrollable) {
    if (panel.left >= bar.right || panel.right <= bar.left ||
        panel.top >= bar.bottom || panel.bottom <= bar.top) return panel;
    const LONG gap = static_cast<LONG>(std::ceil(6 * scale));
    const LONG w = panel.right - panel.left, h = panel.bottom - panel.top;
    const LONG below = bar.bottom + gap, above = bar.top - gap;
    const bool down = below - panel.top <= panel.bottom - above;
    const bool fitsBelow = below + h <= screen.bottom - 2, fitsAbove = above - h >= screen.top + 2;
    if (fitsBelow || fitsAbove) {
        const LONG top = fitsBelow && (down || !fitsAbove) ? below : above - h;
        return {panel.left, top, panel.right, top + h};
    }
    const LONG remain = down ? panel.bottom - below : above - panel.top;
    const RECT clipped{panel.left, down ? below : panel.top, panel.right, down ? panel.bottom : above};
    if (scrollable && remain >= std::max(450 * scale, h * .75)) return clipped;
    const LONG left = bar.left - gap - w, right = bar.right + gap;
    if (left >= screen.left + 2 && (right + w > screen.right - 2 || panel.left - left <= right - panel.left))
        return {left, panel.top, left + w, panel.bottom};
    if (right + w <= screen.right - 2) return {right, panel.top, right + w, panel.bottom};
    if (scrollable && remain >= 300 * scale) return clipped;
    return panel;
}
} // namespace pulse
