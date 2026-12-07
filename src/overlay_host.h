#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

struct OverlayMonitor {
    // Physical desktop pixels, including negative origins. Zero-sized targets are invalid.
    RECT bounds{};
    UINT dpi = 96;
};

struct OverlayTarget {
    HWND hwnd = nullptr;
    RECT bounds{};
    UINT dpi = 96;
};

enum class OverlayEventType { BeginDrag, Drag, EndDrag, CancelDrag, TargetsChanging, TargetsChanged };
struct OverlayEvent {
    OverlayEventType type;
    POINT screenPoint{};
};

class OverlayHost {
public:
    // Called synchronously on the owning UI thread. Only BeginDrag uses the return value:
    // true selects a fish and permits capture, false keeps placement armed without capture.
    // Other events are notifications. Callbacks may update world/renderer state, but must
    // not reenter OverlayHost or throw. Callback dependencies must outlive Destroy().
    using EventHandler = std::function<bool(const OverlayEvent&)>;
    OverlayHost();
    ~OverlayHost();
    OverlayHost(const OverlayHost&) = delete;
    OverlayHost& operator=(const OverlayHost&) = delete;

    // All operations and destruction belong to one UI thread. Set per-monitor DPI
    // awareness before Create so native coordinates are physical. Create starts hidden;
    // attach composition targets before SetVisible(true). No registry/autostart work.
    // nullopt enumerates real monitors; an explicit override uses the same native host
    // path for tests. The override also survives native display/DPI notifications.
    bool Create(HINSTANCE instance, EventHandler handler = {},
                std::optional<std::vector<OverlayMonitor>> monitors = std::nullopt);
    // nullopt returns to real-monitor enumeration. Unchanged monitor HWNDs are reused.
    // CancelDrag precedes TargetsChanging if placement was armed. TargetsChanging
    // exposes OLD targets: detach all GPU/DComp targets here. TargetsChanged exposes
    // committed targets (or the retained old ones after a native resize failure): rebind
    // here. Notifications precede showing newly created HWNDs. No event if unchanged.
    bool ReconcileMonitors(std::optional<std::vector<OverlayMonitor>> monitors = std::nullopt);
    void SetVisible(bool visible);
    bool Visible() const noexcept;
    // Placement temporarily removes WS_EX_TRANSPARENT and registers Escape as a hotkey
    // without activating the monitor window. A registration failure returns false and
    // keeps normal pass-through. Successful release is one-shot EndDrag; Escape,
    // capture loss, hide, topology changes, explicit off and Destroy send CancelDrag.
    // Both restore pass-through, release owned capture and unregister Escape FIRST.
    bool SetPlacementMode(bool enabled);
    bool PlacementMode() const noexcept;
    bool Dragging() const noexcept;
    DWORD LastError() const noexcept; // Win32 error from the last failed bool operation.
    // Sends topology notifications before/after HWND destruction when targets exist.
    // Call while callback dependencies still live; subsequent destruction is harmless.
    void Destroy() noexcept;
    // Borrowed HWNDs/metadata. Never destroy/move these HWNDs. The vector is valid until
    // reconciliation/Destroy; renderer resources must detach at TargetsChanging.
    const std::vector<OverlayTarget>& Targets() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
