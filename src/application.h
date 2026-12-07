#pragma once

#include "fish_world.h"
#include "overlay_host.h"
#include "sprite_renderer.h"
#include <memory>

namespace fish {
enum class ApplicationCommand { TogglePause, ToggleFlight, Hide, Show, Place, AddFish, LeaveOne, Exit };
struct ApplicationOptions {
    bool tray = true;
    bool autostart = true;
    RendererOptions renderer{};
    std::optional<std::vector<OverlayMonitor>> monitors;
};

struct ApplicationSnapshot {
    bool initialized = false;
    bool visible = false;
    bool animationPaused = false;
    bool selectedFlying = false;
    bool effectiveFlying = false;
    bool placement = false;
    bool dragging = false;
    bool running = false;
    HWND controllerWindow = nullptr; // Borrowed, same lifetime as initialized application.
    std::vector<FishState> fish;
    std::vector<OverlayTarget> targets; // Borrowed HWNDs; never destroy or move them.
    RendererDiagnostics renderer{};
};

// Single UI-thread owner of the world, composition targets, tray and scheduling.
// Initialize draws before showing targets. Exceptions leave no native windows;
// Shutdown is idempotent and detaches graphics before destroying their HWNDs.
// Tests choose their desktop before Initialize, disable tray/autostart explicitly,
// and use these same commands/ticks as the native message loop.
class Application {
public:
    Application();
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;
    void Initialize(HINSTANCE instance, ApplicationOptions options = {});
    void Execute(ApplicationCommand command);
    // Opens the native notification-area menu at a physical screen point on
    // this UI thread. The notification callback supplies the cursor position.
    void ShowTrayMenu(POINT screenPoint);
    // One bounded real-time update. Idle time is sampled from Windows by Run;
    // tests supply it directly. No catch-up queue and no drawing while hidden.
    void Tick(double elapsedSeconds, double idleSeconds);
    // Bounded message draining + wait-based cadence. Throws callback failures
    // here, after the Win32 callback has returned, for controlled reporting.
    void Run();
    // Same topology path as native WM_DISPLAYCHANGE/WM_DPICHANGED. nullopt
    // returns to real monitor enumeration; overrides use real native windows.
    void ReconcileMonitors(std::optional<std::vector<OverlayMonitor>> monitors = std::nullopt);
    void RebuildDevice();
    RenderReadback Readback(unsigned targetIndex) const;
    ApplicationSnapshot Snapshot() const;
    void Shutdown() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
