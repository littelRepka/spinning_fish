#include "overlay_host.h"
#include <windowsx.h>
#include <algorithm>
#include <limits>

namespace {
constexpr wchar_t OverlayClass[] = L"SpinningFish.MonitorOverlay";
constexpr DWORD NormalExtendedStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED |
    WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
constexpr int EscapeHotkey = 1;

bool SameBounds(const RECT& left, const RECT& right) noexcept {
    return left.left == right.left && left.top == right.top &&
        left.right == right.right && left.bottom == right.bottom;
}

bool ValidMonitors(const std::vector<OverlayMonitor>& monitors) noexcept {
    if (monitors.empty()) return false;
    for (const auto& monitor : monitors) {
        const auto width = static_cast<long long>(monitor.bounds.right) - monitor.bounds.left;
        const auto height = static_cast<long long>(monitor.bounds.bottom) - monitor.bounds.top;
        if (width <= 0 || height <= 0 || width > (std::numeric_limits<int>::max)() ||
            height > (std::numeric_limits<int>::max)() || monitor.dpi == 0) return false;
    }
    return true;
}

BOOL CALLBACK AddMonitor(HMONITOR monitor, HDC, LPRECT rect, LPARAM context) {
    auto& monitors = *reinterpret_cast<std::vector<OverlayMonitor>*>(context);
    UINT xDpi = 96, yDpi = 96;
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    if (shcore) {
        using GetMonitorDpi = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        auto getDpi = reinterpret_cast<GetMonitorDpi>(GetProcAddress(shcore, "GetDpiForMonitor"));
        if (getDpi) getDpi(monitor, 0, &xDpi, &yDpi);
        FreeLibrary(shcore);
    }
    try { monitors.push_back({*rect, xDpi}); }
    catch (...) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    return TRUE;
}
}

struct OverlayHost::Impl {
    std::vector<OverlayTarget> targets;
    bool visible = false;
    bool placement = false;
    bool dragging = false;
    HWND captureWindow = nullptr;
    POINT lastPoint{};
    HWND hotkeyWindow = nullptr;
    EventHandler handler;
    DWORD lastError = ERROR_SUCCESS;
    HINSTANCE instance = nullptr;
    bool reconciling = false;
    std::optional<std::vector<OverlayMonitor>> monitorOverride;

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            return 0;
        }
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_ERASEBKGND) return 1;
        if (self && !self->reconciling && (message == WM_DISPLAYCHANGE || message == WM_DPICHANGED)) {
            try {
                auto monitors = self->monitorOverride;
                if (message == WM_DPICHANGED && monitors) {
                    for (size_t i = 0; i < self->targets.size(); ++i)
                        if (self->targets[i].hwnd == hwnd) (*monitors)[i].dpi = HIWORD(wparam);
                }
                self->Reconcile(std::move(monitors));
            } catch (...) { self->lastError = ERROR_NOT_ENOUGH_MEMORY; }
            return 0;
        }
        if (self && message == WM_LBUTTONDOWN && self->placement) {
            POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ClientToScreen(hwnd, &point);
            self->lastPoint = point;
            if (!self->dragging && self->Notify(OverlayEventType::BeginDrag, point) && self->placement) {
                SetCapture(hwnd);
                if (GetCapture() == hwnd) {
                    self->captureWindow = hwnd;
                    self->dragging = true;
                } else {
                    self->lastError = ERROR_INVALID_STATE;
                    self->EndPlacement();
                }
            }
            return 0;
        }
        if (self && self->dragging && (message == WM_MOUSEMOVE || message == WM_LBUTTONUP)) {
            POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ClientToScreen(hwnd, &point);
            self->lastPoint = point;
            if (message == WM_LBUTTONUP) self->EndPlacement(OverlayEventType::EndDrag);
            else self->Notify(OverlayEventType::Drag, point);
            return 0;
        }
        if (self && self->placement && (message == WM_CANCELMODE ||
            (message == WM_CAPTURECHANGED && self->dragging) ||
            (message == WM_KEYDOWN && wparam == VK_ESCAPE))) {
            self->EndPlacement();
            return 0;
        }
        if (self && message == WM_HOTKEY && wparam == EscapeHotkey && self->placement) {
            self->EndPlacement();
            return 0;
        }
        if (message == WM_NCDESTROY) SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

    bool Notify(OverlayEventType type, POINT point = {}) noexcept {
        if (!handler) return false;
        try {
            return handler({type, point});
        } catch (...) {
            lastError = ERROR_UNHANDLED_EXCEPTION;
            return false;
        }
    }

    bool SetTransparent(bool transparent) noexcept {
        bool success = true;
        for (const auto& target : targets) {
            const LONG_PTR style = GetWindowLongPtrW(target.hwnd, GWL_EXSTYLE);
            SetLastError(ERROR_SUCCESS);
            const LONG_PTR replacement = transparent ? (style | WS_EX_TRANSPARENT) : (style & ~WS_EX_TRANSPARENT);
            if (!SetWindowLongPtrW(target.hwnd, GWL_EXSTYLE, replacement) && GetLastError()) {
                lastError = GetLastError();
                success = false;
            }
        }
        return success;
    }

    void EndPlacement(OverlayEventType event = OverlayEventType::CancelDrag) noexcept {
        if (!placement) return;
        placement = false;
        dragging = false;
        if (hotkeyWindow) UnregisterHotKey(hotkeyWindow, EscapeHotkey);
        hotkeyWindow = nullptr;
        SetTransparent(true);
        HWND captured = captureWindow;
        captureWindow = nullptr;
        if (captured && GetCapture() == captured) ReleaseCapture();
        Notify(event, lastPoint);
    }

    void Destroy() noexcept {
        EndPlacement();
        if (!targets.empty()) Notify(OverlayEventType::TargetsChanging);
        const bool hadTargets = !targets.empty();
        reconciling = true;
        for (const auto& target : targets) DestroyWindow(target.hwnd);
        targets.clear();
        reconciling = false;
        visible = false;
        instance = nullptr;
        monitorOverride.reset();
        if (hadTargets) Notify(OverlayEventType::TargetsChanged);
        handler = {};
    }

    HWND CreateTarget(const OverlayMonitor& monitor) {
        const auto& rect = monitor.bounds;
        HWND hwnd = CreateWindowExW(NormalExtendedStyle, OverlayClass, L"", WS_POPUP,
            rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
            nullptr, nullptr, instance, this);
        if (!hwnd) { lastError = GetLastError(); return nullptr; }
        if (!SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA)) {
            lastError = GetLastError();
            DestroyWindow(hwnd);
            return nullptr;
        }
        return hwnd;
    }

    bool Reconcile(std::optional<std::vector<OverlayMonitor>> override) {
        if (!instance || reconciling) { lastError = ERROR_INVALID_STATE; return false; }
        std::vector<OverlayMonitor> monitors;
        if (override) monitors = *override;
        else if (!EnumDisplayMonitors(nullptr, nullptr, AddMonitor, reinterpret_cast<LPARAM>(&monitors))) {
            lastError = GetLastError();
            if (!lastError) lastError = ERROR_NOT_FOUND;
            return false;
        }
        if (!ValidMonitors(monitors)) { lastError = ERROR_INVALID_PARAMETER; return false; }
        bool unchanged = targets.size() == monitors.size();
        for (size_t i = 0; unchanged && i < monitors.size(); ++i)
            unchanged = SameBounds(targets[i].bounds, monitors[i].bounds) && targets[i].dpi == monitors[i].dpi;
        if (unchanged) {
            monitorOverride = std::move(override);
            lastError = ERROR_SUCCESS;
            return true;
        }
        reconciling = true;
        struct Reset { bool& value; ~Reset() { value = false; } } reset{reconciling};
        std::vector<OverlayTarget> next;
        next.reserve(monitors.size());
        std::vector<bool> used(targets.size(), false);
        std::vector<size_t> indices(monitors.size(), targets.size());
        // Match unchanged monitor rectangles before reusing a removed/resized target.
        for (size_t i = 0; i < monitors.size(); ++i) {
            for (size_t j = 0; j < targets.size(); ++j) {
                if (!used[j] && SameBounds(monitors[i].bounds, targets[j].bounds)) {
                    indices[i] = j;
                    used[j] = true;
                    break;
                }
            }
        }
        for (size_t i = 0; i < monitors.size(); ++i) {
            if (indices[i] == targets.size()) {
                for (size_t j = 0; j < targets.size(); ++j) {
                    if (!used[j]) { indices[i] = j; used[j] = true; break; }
                }
            }
            HWND hwnd = indices[i] == targets.size() ? CreateTarget(monitors[i]) : targets[indices[i]].hwnd;
            if (!hwnd) {
                for (size_t j = 0; j < next.size(); ++j)
                    if (indices[j] == targets.size()) DestroyWindow(next[j].hwnd);
                return false;
            }
            next.push_back({hwnd, monitors[i].bounds, monitors[i].dpi});
        }
        EndPlacement();
        const bool hadTargets = !targets.empty();
        if (hadTargets) Notify(OverlayEventType::TargetsChanging);
        for (size_t i = 0; i < next.size(); ++i) {
            if (indices[i] == targets.size() || SameBounds(next[i].bounds, targets[indices[i]].bounds)) continue;
            const auto& rect = next[i].bounds;
            if (!SetWindowPos(next[i].hwnd, HWND_TOPMOST, rect.left, rect.top,
                rect.right - rect.left, rect.bottom - rect.top, SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
                lastError = GetLastError();
                for (size_t j = 0; j < next.size(); ++j) {
                    if (indices[j] == targets.size()) DestroyWindow(next[j].hwnd);
                    else {
                        const auto& old = targets[indices[j]].bounds;
                        SetWindowPos(next[j].hwnd, HWND_TOPMOST, old.left, old.top,
                            old.right - old.left, old.bottom - old.top, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                    }
                }
                if (hadTargets) Notify(OverlayEventType::TargetsChanged);
                return false;
            }
        }
        for (size_t i = 0; i < targets.size(); ++i)
            if (!used[i]) DestroyWindow(targets[i].hwnd);
        targets = std::move(next);
        monitorOverride = std::move(override);
        if (hadTargets) Notify(OverlayEventType::TargetsChanged);
        for (const auto& target : targets)
            ShowWindow(target.hwnd, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        lastError = ERROR_SUCCESS;
        return true;
    }

    ~Impl() { Destroy(); }
};

OverlayHost::OverlayHost() : impl_(std::make_unique<Impl>()) {}
OverlayHost::~OverlayHost() = default;
bool OverlayHost::Create(HINSTANCE instance, EventHandler handler, std::optional<std::vector<OverlayMonitor>> monitors) {
    if (!impl_->targets.empty()) {
        impl_->lastError = ERROR_ALREADY_INITIALIZED;
        return false;
    }
    WNDCLASSEXW windowClass{sizeof(WNDCLASSEXW)};
    windowClass.lpfnWndProc = Impl::WindowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = OverlayClass;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        impl_->lastError = GetLastError();
        return false;
    }
    impl_->instance = instance;
    if (!impl_->Reconcile(std::move(monitors))) {
        impl_->instance = nullptr;
        return false;
    }
    impl_->handler = std::move(handler);
    return true;
}
void OverlayHost::SetVisible(bool visible) {
    if (impl_->targets.empty()) return;
    impl_->visible = visible;
    if (!visible) impl_->EndPlacement();
    for (const auto& target : impl_->targets)
        ShowWindow(target.hwnd, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}
bool OverlayHost::ReconcileMonitors(std::optional<std::vector<OverlayMonitor>> monitors) {
    return impl_->Reconcile(std::move(monitors));
}
bool OverlayHost::Visible() const noexcept { return impl_->visible; }
bool OverlayHost::SetPlacementMode(bool enabled) {
    if (enabled == impl_->placement) return true;
    if (!enabled) {
        impl_->EndPlacement();
        return true;
    }
    if (!impl_->visible || impl_->targets.empty()) {
        impl_->lastError = ERROR_INVALID_STATE;
        return false;
    }
    HWND hwnd = impl_->targets.front().hwnd;
    if (!RegisterHotKey(hwnd, EscapeHotkey, MOD_NOREPEAT, VK_ESCAPE)) {
        impl_->lastError = GetLastError();
        return false;
    }
    impl_->hotkeyWindow = hwnd;
    if (!impl_->SetTransparent(false)) {
        UnregisterHotKey(hwnd, EscapeHotkey);
        impl_->hotkeyWindow = nullptr;
        impl_->SetTransparent(true);
        return false;
    }
    impl_->placement = true;
    impl_->lastError = ERROR_SUCCESS;
    return true;
}
bool OverlayHost::PlacementMode() const noexcept { return impl_->placement; }
bool OverlayHost::Dragging() const noexcept { return impl_->dragging; }
DWORD OverlayHost::LastError() const noexcept { return impl_->lastError; }
void OverlayHost::Destroy() noexcept { impl_->Destroy(); }
const std::vector<OverlayTarget>& OverlayHost::Targets() const noexcept {
    return impl_->targets;
}
