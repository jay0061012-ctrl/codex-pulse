#include "strip.hpp"
#include "hover.hpp"

#include <windowsx.h>
#include <d3d11.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dcomp.lib")

namespace pulse {
namespace {

using Microsoft::WRL::ComPtr;
using Pixels = std::vector<BYTE>;
constexpr wchar_t WindowClass[] = L"CodexPulse.InlineControl";

struct Frame {
    HWND parent{};
    DWORD pid{};
    int x{}, y{}, width{}, height{}; // Parent client pixels
    double stride{}, dpi{};
    std::shared_ptr<const Pixels> pixels;
    int parentWidth{}, parentHeight{};

    bool sameSize(const Frame& old) const {
        return width == old.width && height == old.height;
    }
    bool samePlace(const Frame& old) const {
        return parent == old.parent && pid == old.pid && x == old.x && y == old.y &&
               parentWidth == old.parentWidth && parentHeight == old.parentHeight && sameSize(old);
    }
};

bool matchesHost(const Frame& frame, bool isolated) {
    DWORD pid{};
    RECT client{};
    return frame.parent && GetWindowThreadProcessId(frame.parent, &pid) && pid == frame.pid &&
           (!frame.parentWidth || (GetClientRect(frame.parent, &client) &&
             client.right == frame.parentWidth && client.bottom == frame.parentHeight)) &&
           (!isolated || (pid == GetCurrentProcessId() && !IsWindowVisible(frame.parent)));
}

// USER can reposition or scale an existing child independently, for
// example when a per-monitor DPI transition completes after our draw.
bool atTarget(HWND child, const Frame& frame) {
    RECT actual{};
    if (!GetClientRect(child, &actual) || actual.right != frame.width || actual.bottom != frame.height)
        return false;
    SetLastError(ERROR_SUCCESS);
    if (!MapWindowPoints(child, frame.parent, reinterpret_cast<POINT*>(&actual), 2) &&
        GetLastError() != ERROR_SUCCESS) return false;
    return actual.left == frame.x && actual.top == frame.y;
}

// The two strips share a parent. A sibling strip above this one is already
// in the right layer. Raising both to HWND_TOP on every frame causes churn.
bool needsRaise(HWND child) {
    HWND above = GetWindow(child, GW_HWNDPREV);
    if (!above) return false;
    DWORD pid{};
    GetWindowThreadProcessId(above, &pid);
    if (pid == GetCurrentProcessId() &&
        GetClassLongPtrW(above, GCW_ATOM) == GetClassLongPtrW(child, GCW_ATOM))
        above = GetWindow(above, GW_HWNDPREV);
    return above != nullptr;
}

// The icons have already been rasterized. A small WARP device can transfer
// them without a separate hardware driver context for this process.
class Composition {
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDCompositionDevice> device;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<IDCompositionSurface> surface;
    int width{}, height{};
    bool hardware{};

    bool init(HWND child) {
        ComPtr<ID3D11Device> d3d;
        ComPtr<IDXGIDevice> dxgi;
        auto driver = hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        // One small upload on our dedicated thread needs no WARP worker pool.
        if (!hardware) flags |= D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
        return SUCCEEDED(D3D11CreateDevice(nullptr, driver, nullptr, flags,
                        nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, &context)) &&
               SUCCEEDED(d3d.As(&dxgi)) &&
               SUCCEEDED(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&device))) &&
               SUCCEEDED(device->CreateTargetForHwnd(child, TRUE, &target)) &&
               SUCCEEDED(device->CreateVisual(&visual)) &&
               SUCCEEDED(target->SetRoot(visual.Get()));
    }

    bool upload(HWND child, const Frame& frame) {
        if (!device && !init(child)) return false;
        if (!surface || width != frame.width || height != frame.height) {
            width = frame.width;
            height = frame.height;
            if (FAILED(device->CreateSurface(width, height, DXGI_FORMAT_B8G8R8A8_UNORM,
                    DXGI_ALPHA_MODE_PREMULTIPLIED, surface.ReleaseAndGetAddressOf())) ||
                FAILED(visual->SetContent(surface.Get()))) return false;
        }
        POINT origin{};
        ComPtr<IDXGISurface> data;
        if (FAILED(surface->BeginDraw(nullptr, IID_PPV_ARGS(&data), &origin))) return false;
        ComPtr<ID3D11Texture2D> texture;
        HRESULT hr = data.As(&texture);
        if (SUCCEEDED(hr)) {
            // BeginDraw may return a subregion of a larger composition atlas.
            D3D11_BOX dest{UINT(origin.x), UINT(origin.y), 0,
                           UINT(origin.x + width), UINT(origin.y + height), 1};
            context->UpdateSubresource(texture.Get(), 0, &dest, frame.pixels->data(), UINT(width * 4), 0);
        }
        texture.Reset();
        data.Reset();
        return SUCCEEDED(surface->EndDraw()) && SUCCEEDED(hr) && SUCCEEDED(device->Commit());
    }

public:
    void reset() {
        surface.Reset();
        visual.Reset();
        target.Reset();
        device.Reset();
        context.Reset();
        hardware = false;
    }
    bool draw(HWND child, const Frame& frame) {
        if (upload(child, frame)) return true;
        if (hardware) return false;
        // A target is exclusive to its HWND. Release even partially bound
        // resources before retrying the same frame on hardware.
        reset();
        hardware = true;
        return upload(child, frame);
    }
};

bool clipForTest(HWND child) {
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region) return false;
    if (SetWindowRgn(child, region, FALSE)) return true; // USER32 now owns it.
    DeleteObject(region);
    return false;
}

} // namespace

struct InlineControl::Impl {
    Mouse mouse;
    const bool isolated, single;
    std::atomic<HWND> exposed{nullptr};
    std::unique_ptr<void, decltype(&CloseHandle)> wake{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    std::mutex gate;
    Frame pending;
    bool stopping{}, detach{};
    std::thread worker;

    // Only the child thread accesses the following state.
    HWND child{};
    Composition canvas;
    Frame displayed;
    int pressed{};
    RECT original{};
    POINT down{};
    double strideAtPress{}, dpiAtPress{};

    Impl(Mouse callback, bool test, bool ring) : mouse(std::move(callback)), isolated(test), single(ring) {
        if (!wake) throw std::runtime_error("Cannot create inline event");
        worker = std::thread([this] { run(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(gate);
            stopping = true;
            exposed = nullptr;
        }
        SetEvent(wake.get());
        worker.join();
    }

    void cancel(HWND h) {
        pressed = 0;
        if (!isolated && GetCapture() == h) ReleaseCapture();
    }

    int chipAt(POINT pt) const {
        if (single) return PtInRect(&original, pt) ? 1 : 0;
        return HoverState::ChipAt(pt, original, strideAtPress);
    }

    void pointer(HWND h, UINT msg, WPARAM keys, LPARAM coords) {
        POINT client{GET_X_LPARAM(coords), GET_Y_LPARAM(coords)};
        POINT pt = client;
        if (!ClientToScreen(h, &pt) || h != exposed) {
            cancel(h);
            return;
        }
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
            // Anchor both ends of this click to the displayed frame. A
            // stationary release may lie outside a resized child's left edge.
            LONG x = pt.x - client.x, y = pt.y - client.y;
            original = {x, y, x + displayed.width, y + displayed.height};
            down = pt;
            strideAtPress = displayed.stride;
            dpiAtPress = displayed.dpi;
            pressed = chipAt(pt);
            if (!pressed) cancel(h);
            else if (!isolated) SetCapture(h);
            return;
        }
        if (msg == WM_MOUSEMOVE && pressed && !(keys & MK_LBUTTON)) cancel(h);
        if (!pressed || msg == WM_RBUTTONUP) {
            if (msg != WM_LBUTTONUP && mouse) mouse(h, msg, pt, 0);
            return;
        }
        const int id = pressed;
        bool valid = HoverState::Clicked(id, chipAt(pt), down, pt, dpiAtPress);
        if (msg == WM_MOUSEMOVE && valid) return;
        cancel(h);
        if (msg == WM_LBUTTONUP && valid && mouse) mouse(h, msg, pt, id);
    }

    static LRESULT CALLBACK windowProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE) {
            auto* initializer = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(initializer->lpCreateParams));
        }
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!self) return DefWindowProcW(h, msg, w, l);
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_NCHITTEST: return HTCLIENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_MOUSEMOVE: case WM_RBUTTONUP:
            // No exception from a consumer may escape a Win32 callback.
            try { self->pointer(h, msg, w, l); }
            catch (...) { self->cancel(h); }
            return 0;
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: self->cancel(h); return 0;
        case WM_CONTEXTMENU: return 0;
        case WM_CAPTURECHANGED: self->pressed = 0; break;
        case WM_CANCELMODE: case WM_DESTROY: self->cancel(h); break;
        case WM_NCDESTROY:
            self->exposed = nullptr;
            self->child = nullptr;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            break;
        }
        return DefWindowProcW(h, msg, w, l);
    }

    bool create(HWND parent) {
        if (!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),
                                          GetWindowDpiAwarenessContext(parent))) return false;
        static const ATOM cls = [] {
            WNDCLASSW wc{};
            wc.lpfnWndProc = windowProc;
            wc.style = CS_DBLCLKS;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = WindowClass;
            return RegisterClassW(&wc);
        }();
        if (!cls) return false;
        child = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY,
                    MAKEINTATOM(cls), L"Codex Pulse · 内嵌状态条", WS_CHILD | WS_CLIPSIBLINGS,
                    0, 0, 1, 1, parent, nullptr, GetModuleHandleW(nullptr), this);
        return child && GetParent(child) == parent && (!isolated || clipForTest(child));
    }

    void release() {
        exposed = nullptr;
        canvas.reset();
        displayed = {};
        if (child) DestroyWindow(child);
        child = nullptr;
    }

    bool flush() {
        Frame frame;
        bool rebind;
        {
            std::lock_guard<std::mutex> lock(gate);
            if (stopping) return false;
            frame = pending;
            rebind = std::exchange(detach, false);
        }
        if (!matchesHost(frame, isolated)) {
            release();
            return true;
        }
        if (rebind || !child || GetParent(child) != frame.parent) {
            release();
            if (!create(frame.parent)) {
                release();
                return true;
            }
        }
        if (frame.pixels != displayed.pixels || !frame.sameSize(displayed)) {
            if (!canvas.draw(child, frame)) {
                release();
                return true;
            }
        }
        // Device creation can outlive a layout change. Suppress stale first
        // placements and let the coalesced next frame supply the final bounds.
        {
            std::lock_guard<std::mutex> lock(gate);
            if (stopping) return false;
            if (detach || !frame.samePlace(pending) || frame.pixels != pending.pixels) {
                displayed.pixels.reset();
                return true;
            }
        }
        const bool raise = needsRaise(child);
        if (!frame.samePlace(displayed) || raise || (!isolated && !IsWindowVisible(child)) || !atTarget(child,frame)) {
            UINT flags = SWP_NOACTIVATE | (isolated ? SWP_HIDEWINDOW : SWP_SHOWWINDOW);
            if (!raise) flags |= SWP_NOZORDER;
            if (!SetWindowPos(child, HWND_TOP, frame.x, frame.y, frame.width, frame.height, flags)) {
                release();
                return true;
            }
        }
        displayed = std::move(frame);
        std::lock_guard<std::mutex> lock(gate);
        if (!stopping && !detach) exposed = child;
        return true;
    }

    void run() {
        HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        HANDLE event = wake.get();
        for (;;) {
            DWORD status = MsgWaitForMultipleObjectsEx(1, &event, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (status == WAIT_FAILED) break;
            // MWMO_INPUTAVAILABLE can report queued input even when the event
            // is also signaled. Check it explicitly before another input batch.
            if ((status == WAIT_OBJECT_0 || WaitForSingleObject(event, 0) == WAIT_OBJECT_0) && !flush()) break;
            MSG msg{};
            constexpr int batch = 32;
            for (int i = 0; i < batch && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        release();
        if (SUCCEEDED(com)) CoUninitialize();
    }
};

InlineControl::InlineControl(Mouse mouse, bool isolatedTest, bool single)
    : impl_(std::make_unique<Impl>(std::move(mouse), isolatedTest, single)) {}
InlineControl::~InlineControl() = default;

void InlineControl::Present(HWND parent, DWORD pid, RECT bounds, double stridePx,
                            double dpi, const void* bgra, std::size_t byteCount, const RECT* client) {
    const auto width = int64_t(bounds.right) - bounds.left;
    const auto height = int64_t(bounds.bottom) - bounds.top;
    POINT origin{bounds.left, bounds.top};
    if (!bgra || width <= 0 || height <= 0 || width > 8192 || height > 8192 ||
        byteCount != std::size_t(width * height * 4) || !(stridePx > 0) || !(dpi > 0) ||
        !std::isfinite(stridePx) || !std::isfinite(dpi) || !parent ||
        (client ? IsRectEmpty(client) : !ScreenToClient(parent, &origin))) {
        Clear();
        return;
    }
    Frame next{parent, pid, origin.x, origin.y, int(width), int(height), stridePx, dpi, {}};
    if (client) {
        next.x -= client->left;
        next.y -= client->top;
        next.parentWidth = client->right - client->left;
        next.parentHeight = client->bottom - client->top;
    }
    auto& state = *impl_;
    std::lock_guard<std::mutex> lock(state.gate);
    const auto& old = state.pending;
    if (old.pixels && old.pixels->size() == byteCount &&
        (state.isolated || std::memcmp(old.pixels->data(), bgra, byteCount) == 0)) {
        next.pixels = old.pixels;
    } else if (state.isolated) {
        // Even a test that passes an opaque image cannot upload visible ink.
        next.pixels = std::make_shared<Pixels>(byteCount, BYTE{});
    } else {
        const auto* bytes = static_cast<const BYTE*>(bgra);
        next.pixels = std::make_shared<Pixels>(bytes, bytes + byteCount);
    }
    if (old.parent != parent || old.pid != pid) {
        state.exposed = nullptr;
        state.detach = true;
    }
    state.pending = std::move(next);
    SetEvent(state.wake.get());
}

void InlineControl::Clear() {
    auto& state = *impl_;
    std::lock_guard<std::mutex> lock(state.gate);
    if (!state.pending.parent) return;
    state.pending = {};
    state.detach = true;
    state.exposed = nullptr;
    SetEvent(state.wake.get());
}

HWND InlineControl::Handle() const {
    return impl_->exposed.load();
}

} // namespace pulse
