#include "application.h"
#include "native_desktop.h"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

BOOL CALLBACK countProcessWindow(HWND window, LPARAM parameter) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) ++*reinterpret_cast<unsigned*>(parameter);
    return TRUE;
}

unsigned nativeWindowCount() {
    unsigned count = 0;
    SetLastError(ERROR_SUCCESS);
    const BOOL enumerated = EnumDesktopWindows(GetThreadDesktop(GetCurrentThreadId()),
        countProcessWindow, reinterpret_cast<LPARAM>(&count));
    require(enumerated || GetLastError() == ERROR_SUCCESS, "cannot enumerate private-desktop windows");
    return count;
}

void startupAndShutdown() {
    fish::Application app;
    fish::ApplicationOptions options;
    options.tray = false;
    options.autostart = false;
    options.renderer.useWarp = true;
    options.monitors = std::vector<OverlayMonitor>{{{-320, -100, 0, 220}, 144}, {{0, -100, 320, 220}, 96}};
    app.Initialize(GetModuleHandleW(nullptr), options);
    const auto started = app.Snapshot();
    require(started.fish.size() == 1 && started.fish.front().animation == fish::AnimationKind::NewYear,
            "startup must retain one NewYear fish");
    require(started.visible && started.targets.size() == 2 && started.renderer.targetCount == 2,
            "startup must attach one visible drawing window per monitor");
    require(started.renderer.decodedFrames == 24 && started.renderer.presents == 2,
            "startup must decode all frames and submit the initial scene once per monitor");
    app.Shutdown();
    for (const auto& target : started.targets)
        require(!IsWindow(target.hwnd), "shutdown must release every drawing window");
    require(!app.Snapshot().initialized, "shutdown must reset the public application state");
}

void commandsAndRealTimeKeepTheWindowAndGpuBudgetConstant() {
    fish::Application app;
    fish::ApplicationOptions options;
    options.tray = options.autostart = false;
    options.renderer.useWarp = true;
    options.monitors = std::vector<OverlayMonitor>{{{0, 0, 640, 480}, 96}};
    app.Initialize(GetModuleHandleW(nullptr), options);
    const auto initial = app.Snapshot();
    app.Execute(fish::ApplicationCommand::TogglePause);
    const auto paused = app.Snapshot();
    app.Tick(0.5, 0);
    require(app.Snapshot().renderer.presents == paused.renderer.presents,
            "unchanged paused scene must not draw or Present");
    app.Tick(0.5, 120);
    auto inactive = app.Snapshot();
    require(inactive.effectiveFlying && !inactive.selectedFlying &&
            inactive.fish.front().position.x != initial.fish.front().position.x,
            "inactivity must move a paused fish without changing the selected flight mode");
    require(inactive.fish.front().frame == paused.fish.front().frame,
            "animation pause must retain its frame during flight");
    app.Tick(0, 0);
    require(!app.Snapshot().effectiveFlying, "input must restore the selected corner mode");
    app.Execute(fish::ApplicationCommand::ToggleFlight);
    app.Tick(0.1, 0);
    require(app.Snapshot().selectedFlying && app.Snapshot().effectiveFlying,
            "explicit flight must survive recent input");
    app.Execute(fish::ApplicationCommand::Hide);
    const auto hidden = app.Snapshot();
    const auto windows = nativeWindowCount();
    const auto userObjects = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    const auto gdiObjects = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 1000; ++i) app.Execute(fish::ApplicationCommand::AddFish);
    app.Tick(0.5, 121);
    const auto many = app.Snapshot();
    require(!many.visible && many.fish.size() == 1001 && many.renderer.presents == hidden.renderer.presents &&
            many.renderer.drawCalls == hidden.renderer.drawCalls,
            "hidden commands and ticks must not render or Present");
    require(many.targets.front().hwnd == initial.targets.front().hwnd && many.renderer.targetCount == 1 &&
            many.renderer.atlasUploads == initial.renderer.atlasUploads &&
            many.renderer.deviceGeneration == initial.renderer.deviceGeneration &&
            nativeWindowCount() == windows && GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) == userObjects &&
            GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == gdiObjects,
            "adding fish must reuse the monitor window and shared GPU atlas");
    app.Execute(fish::ApplicationCommand::Show);
    const auto allShown = app.Snapshot();
    require(allShown.visible && allShown.fish.size() == 1001 &&
            allShown.renderer.presents == hidden.renderer.presents + 1 &&
            allShown.renderer.submittedSprites == hidden.renderer.submittedSprites + 1001 &&
            allShown.renderer.atlasUploads == initial.renderer.atlasUploads && nativeWindowCount() == windows &&
            GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) == userObjects &&
            GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == gdiObjects,
            "showing 1001 fish must submit one current scene without per-fish native resources");
    app.Execute(fish::ApplicationCommand::Hide);
    app.Execute(fish::ApplicationCommand::LeaveOne);
    app.Execute(fish::ApplicationCommand::Show);
    const auto shown = app.Snapshot();
    require(shown.fish.size() == 1 && shown.visible && shown.renderer.presents == hidden.renderer.presents + 2,
            "show must draw the latest scene once without replaying hidden frames");
    require(shown.fish.front().id == initial.fish.front().id,
            "leave one must preserve the initial fish");
    app.Execute(fish::ApplicationCommand::Exit);
    require(!app.Snapshot().running, "exit command must stop the same application loop used by Win32");
}

void nativePlacementMovesOneBaseAndCancellationRestoresIt() {
    fish::Application app;
    fish::ApplicationOptions options;
    options.tray = options.autostart = false;
    options.renderer.useWarp = true;
    options.monitors = std::vector<OverlayMonitor>{{{0, 0, 640, 480}, 96}};
    app.Initialize(GetModuleHandleW(nullptr), options);
    app.Execute(fish::ApplicationCommand::TogglePause);
    const auto original = app.Snapshot();
    const HWND overlay = original.targets.front().hwnd;
    app.Execute(fish::ApplicationCommand::Place);
    require(app.Snapshot().placement && !(GetWindowLongPtrW(overlay, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
            "Place must arm world selection and native input together");
    SendMessageW(overlay, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
    require(!app.Snapshot().dragging && GetCapture() != overlay,
            "empty-area selection must leave placement armed without capture");
    const auto& position = original.fish.front().position;
    SendMessageW(overlay, WM_LBUTTONDOWN, MK_LBUTTON,
                 MAKELPARAM(static_cast<int>(position.x) + 10, static_cast<int>(position.y) + 10));
    require(app.Snapshot().dragging, "selecting a fish must acquire native capture");
    SendMessageW(overlay, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(110, 110));
    SendMessageW(overlay, WM_LBUTTONUP, 0, MAKELPARAM(130, 130));
    const auto placed = app.Snapshot();
    require(!placed.placement && !placed.dragging && placed.fish.front().base.x == 120 &&
            placed.fish.front().base.y == 120,
            "mouse release must commit the selected base once with its grab offset");
    require((GetWindowLongPtrW(overlay, GWL_EXSTYLE) & WS_EX_TRANSPARENT) && placed.targets.front().hwnd == overlay,
            "placement must restore pass-through without moving or replacing the monitor window");
    app.Execute(fish::ApplicationCommand::Place);
    SendMessageW(overlay, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(130, 130));
    SendMessageW(overlay, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(210, 210));
    SendMessageW(overlay, WM_HOTKEY, 1, MAKELPARAM(MOD_NOREPEAT, VK_ESCAPE));
    const auto cancelled = app.Snapshot();
    require(!cancelled.placement && cancelled.fish.front().base.x == 120 &&
            cancelled.fish.front().position.x == 120 && GetCapture() != overlay,
            "Escape must roll back only the selected fish and release native capture");
    app.Execute(fish::ApplicationCommand::Place);
    SendMessageW(overlay, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(130, 130));
    SendMessageW(overlay, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(210, 210));
    const auto beforeHide = app.Snapshot().renderer.presents;
    app.Execute(fish::ApplicationCommand::Hide);
    require(!app.Snapshot().placement && app.Snapshot().renderer.presents == beforeHide,
            "hiding a selected drag must cancel placement without drawing the rollback");
}

void topologyAndDeviceRecoveryUseTheSameSceneAndLifecycle() {
    fish::Application app;
    fish::ApplicationOptions options;
    options.tray = options.autostart = false;
    options.renderer = {true, true};
    options.monitors = std::vector<OverlayMonitor>{{{-640, -100, 0, 380}, 96}};
    app.Initialize(GetModuleHandleW(nullptr), options);
    app.Execute(fish::ApplicationCommand::TogglePause);
    const auto initial = app.Snapshot();
    app.Execute(fish::ApplicationCommand::Place);
    const auto base = initial.fish.front().base;
    SendMessageW(initial.targets.front().hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 MAKELPARAM(static_cast<int>(base.x) + 650, static_cast<int>(base.y) + 110));
    SendMessageW(initial.targets.front().hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(100, 100));
    app.ReconcileMonitors(std::vector<OverlayMonitor>{{{-320, -100, 0, 220}, 144}, {{0, -100, 320, 220}, 96}});
    const auto changed = app.Snapshot();
    require(!changed.placement && !changed.dragging && changed.targets.size() == 2 &&
            changed.renderer.targetCount == 2 && changed.targets.front().hwnd == initial.targets.front().hwnd,
            "topology must cancel placement, reuse native targets and rebind composition safely");
    require(changed.fish.front().base.x == -100 && changed.fish.front().base.y == 100,
            "topology must restore the pre-drag base before projecting it onto the new monitors");
    auto image = app.Readback(0);
    require(image.width == 320 && image.height == 320, "composition must use reconciled physical dimensions");
    const auto expected = image.bgra;
    app.RebuildDevice();
    const auto rebuilt = app.Snapshot();
    require(rebuilt.renderer.deviceGeneration == changed.renderer.deviceGeneration + 1 &&
            app.Readback(0).bgra == expected,
            "public device recovery must redraw the current scene without recreating HWNDs");
    RECT suggested{100, 100, 580, 580};
    SendMessageW(changed.targets.front().hwnd, WM_DPICHANGED, MAKELONG(192, 192), reinterpret_cast<LPARAM>(&suggested));
    require(app.Snapshot().targets.front().dpi == 192 && app.Readback(0).width == 320,
            "native DPI notifications must traverse the same composition rebind path");
    const auto beforeDisplay = app.Snapshot();
    SendMessageW(changed.targets.front().hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(320, 320));
    require(app.Snapshot().targets.front().hwnd == changed.targets.front().hwnd &&
            app.Snapshot().renderer.presents == beforeDisplay.renderer.presents,
            "unchanged native display notification must preserve targets without redrawing");
    app.Execute(fish::ApplicationCommand::Hide);
    const auto beforeHiddenRecovery = app.Snapshot();
    app.RebuildDevice();
    app.ReconcileMonitors(std::vector<OverlayMonitor>{{{0, -100, 320, 220}, 144}});
    const auto removedMonitor = app.Snapshot();
    require(!removedMonitor.visible && removedMonitor.targets.size() == 1 &&
            removedMonitor.targets.front().hwnd == changed.targets.back().hwnd &&
            !IsWindow(changed.targets.front().hwnd) && removedMonitor.renderer.targetCount == 1 &&
            removedMonitor.renderer.deviceGeneration == beforeHiddenRecovery.renderer.deviceGeneration + 1 &&
            removedMonitor.renderer.presents == beforeHiddenRecovery.renderer.presents &&
            removedMonitor.renderer.drawCalls == beforeHiddenRecovery.renderer.drawCalls,
            "hidden GPU recovery and monitor removal must release the old target without drawing");
    require(removedMonitor.fish.front().base.x >= 0 && removedMonitor.fish.front().base.x <= 260 &&
            removedMonitor.fish.front().base.y >= -100 && removedMonitor.fish.front().base.y <= 100 &&
            removedMonitor.fish.front().position.x >= 0 && removedMonitor.fish.front().position.x <= 260 &&
            removedMonitor.fish.front().position.y >= -100 && removedMonitor.fish.front().position.y <= 100,
            "monitor removal must keep the entire fish inside the remaining physical monitor");
    app.Execute(fish::ApplicationCommand::Show);
    require(app.Snapshot().renderer.presents == beforeHiddenRecovery.renderer.presents + 1 &&
            app.Readback(0).width == 320,
            "show after hidden recovery must render once using the surviving monitor");
    app.Shutdown();
    app.Initialize(GetModuleHandleW(nullptr), options);
    require(app.Snapshot().fish.size() == 1, "shutdown must release GPU ownership and permit a clean restart");
    app.Shutdown();
    options.monitors = std::vector<OverlayMonitor>{{{0, 0, 0, 480}, 96}};
    bool rejected = false;
    try { app.Initialize(GetModuleHandleW(nullptr), options); } catch (const std::exception&) { rejected = true; }
    require(rejected && !app.Snapshot().initialized && app.Snapshot().targets.empty(),
            "failed initialization must release partial windows and allow caller-controlled recovery");
}

void nativeLoopUsesElapsedTimeAndClosesThroughTheController() {
    fish::Application app;
    fish::ApplicationOptions options;
    options.tray = options.autostart = false;
    options.renderer.useWarp = true;
    options.monitors = std::vector<OverlayMonitor>{{{0, 0, 320, 320}, 96}};
    app.Initialize(GetModuleHandleW(nullptr), options);
    const auto initial = app.Snapshot();
    require(IsWindow(initial.controllerWindow), "application must own one controller for native commands and tray");
    std::thread closer([window = initial.controllerWindow] {
        std::this_thread::sleep_for(std::chrono::milliseconds(240));
        PostMessageW(window, WM_CLOSE, 0, 0);
    });
    try { app.Run(); } catch (...) { closer.join(); throw; }
    closer.join();
    const auto stopped = app.Snapshot();
    require(!stopped.running && stopped.fish.front().animationTime > 0 &&
            stopped.renderer.presents > initial.renderer.presents,
            "native loop must advance actual elapsed time and dispatch close without per-fish timers");
    app.Shutdown();
    require(!IsWindow(initial.controllerWindow), "shutdown must also destroy the controller window");
}

void CALLBACK closeNativeMenu(HWND, UINT, UINT_PTR, DWORD) noexcept { EndMenu(); }

void nativeTrayMenuKeepsAnimationRunning() {
    fish::Application app;
    fish::ApplicationOptions options;
    options.tray = options.autostart = false;
    options.renderer.useWarp = true;
    options.monitors = std::vector<OverlayMonitor>{{{0, 0, 400, 300}, 96}};
    app.Initialize(GetModuleHandleW(nullptr), options);
    const auto initial = app.Snapshot();
    const UINT_PTR closer = SetTimer(nullptr, 0, 350, closeNativeMenu);
    require(closer != 0, "cannot schedule private native menu close");
    try { app.ShowTrayMenu({30, 30}); } catch (...) { KillTimer(nullptr, closer); throw; }
    KillTimer(nullptr, closer);
    const auto afterMenu = app.Snapshot();
    require(afterMenu.fish.front().animationTime >= 0.1 &&
            afterMenu.renderer.presents > initial.renderer.presents,
            "native menu loop must advance animation and submit frames before returning");
}
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        test_support::onPrivateDesktop(L"SpinningFishApplicationTests", [](HDESK) {
            startupAndShutdown();
            commandsAndRealTimeKeepTheWindowAndGpuBudgetConstant();
            nativePlacementMovesOneBaseAndCancellationRestoresIt();
            topologyAndDeviceRecoveryUseTheSameSceneAndLifecycle();
            nativeLoopUsesElapsedTimeAndClosesThroughTheController();
            nativeTrayMenuKeepsAnimationRunning();
            require(nativeWindowCount() == 0, "application scenarios must leave no process windows");
        });
    } catch (const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
    std::cout << "PASS: Application public seam (private desktop)\n";
}
