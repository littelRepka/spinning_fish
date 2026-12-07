#include "overlay_host.h"
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <chrono>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

LRESULT CALLBACK UnderlayProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

int RunUnderlayProcess() {
    WNDCLASSW cls{};
    cls.lpfnWndProc = UnderlayProc;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"SpinningFish.TestUnderlay";
    if (!RegisterClassW(&cls)) return 2;
    HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, cls.lpszClassName,
        L"", WS_POPUP, 0, 0, 640, 480, nullptr, nullptr, cls.hInstance, nullptr);
    if (!hwnd) return 3;
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    DWORD written = 0;
    if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), &hwnd, sizeof(hwnd), &written, nullptr)) {
        DestroyWindow(hwnd);
        return 4;
    }
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}

class UnderlayProcess {
public:
    UnderlayProcess() {
        SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE write = nullptr;
        Require(CreatePipe(&read_, &write, &attributes, 0) != FALSE, "underlay pipe should open");
        SetHandleInformation(read_, HANDLE_FLAG_INHERIT, 0);
        wchar_t executable[MAX_PATH]{};
        GetModuleFileNameW(nullptr, executable, MAX_PATH);
        std::wstring command = L"\"" + std::wstring(executable) + L"\" --underlay";
        wchar_t desktopName[256]{};
        DWORD needed = 0;
        GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME,
            desktopName, sizeof(desktopName), &needed);
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        startup.lpDesktop = desktopName;
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = write;
        PROCESS_INFORMATION process{};
        const BOOL launched = CreateProcessW(executable, command.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
        CloseHandle(write);
        if (!launched) { CloseHandle(read_); read_ = nullptr; throw std::runtime_error("underlay process should launch on private desktop"); }
        process_ = process.hProcess;
        CloseHandle(process.hThread);
    }
    HWND ReadyWindow() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        DWORD available = 0;
        while (std::chrono::steady_clock::now() < deadline) {
            if (!PeekNamedPipe(read_, nullptr, 0, nullptr, &available, nullptr)) break;
            if (available >= sizeof(HWND)) {
                DWORD read = 0;
                if (ReadFile(read_, &hwnd_, sizeof(hwnd_), &read, nullptr) && read == sizeof(hwnd_)) return hwnd_;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        throw std::runtime_error("underlay process did not create its private-desktop window");
    }
    ~UnderlayProcess() {
        if (hwnd_) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        if (process_) {
            if (WaitForSingleObject(process_, 2000) != WAIT_OBJECT_0) {
                TerminateProcess(process_, 5);
                WaitForSingleObject(process_, 2000);
            }
            CloseHandle(process_);
        }
        if (read_) CloseHandle(read_);
    }
private:
    HANDLE read_ = nullptr;
    HANDLE process_ = nullptr;
    HWND hwnd_ = nullptr;
};

void TwoMonitorTargetsPreservePhysicalCoordinates() {
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{
        {{-1600, -200, 0, 700}, 120}, {{0, 0, 1920, 1080}, 144}}),
        "Create should succeed on a private desktop");
    Require(host.Targets().size() == 2, "one native target is required per monitor");
    const auto& left = host.Targets().front();
    Require(IsWindow(left.hwnd) != FALSE, "target must expose a live HWND");
    RECT rect{};
    Require(GetWindowRect(left.hwnd, &rect) != FALSE, "window rect must be readable");
    Require(rect.left == -1600 && rect.top == -200 && rect.right == 0 && rect.bottom == 700,
            "native target must preserve physical coordinates and negative origin");
    Require(left.dpi == 120, "target must preserve its monitor DPI");
}

void ShowHideKeepsTargetsAndDestructionDoesNotQuitThePump() {
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{
        {{0, 0, 640, 480}, 96}}), "Create should succeed");
    HWND hwnd = host.Targets().front().hwnd;
    Require(!IsWindowVisible(hwnd), "targets should start hidden for renderer attachment");
    host.SetVisible(true);
    Require(host.Visible() && IsWindowVisible(hwnd), "Show should reveal existing target");
    host.SetVisible(false);
    Require(!host.Visible() && !IsWindowVisible(hwnd), "Hide should hide existing target");
    Require(host.Targets().size() == 1 && host.Targets().front().hwnd == hwnd,
            "show/hide must not allocate a new window");
    host.Destroy();
    Require(host.Targets().empty() && !IsWindow(hwnd), "Destroy should release all target HWNDs");
    MSG message{};
    Require(!PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE),
            "destroying overlays must not quit the controller message pump");
}

void InvalidCreationLeavesNoPartialTargetsAndAllowsRetry() {
    HWND saved = nullptr;
    {
        OverlayHost host;
        Require(!host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{
            {{0, 0, 640, 480}, 96}, {{640, 0, 640, 480}, 96}}),
            "zero-width monitor must fail creation");
        Require(host.LastError() == ERROR_INVALID_PARAMETER && host.Targets().empty(),
                "failed creation must report a useful error and leave no partial HWNDs");
        Require(host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{
            {{0, 0, 640, 480}, 96}}), "host should be reusable after failed creation");
        saved = host.Targets().front().hwnd;
        Require(!host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{
            {{0, 0, 640, 480}, 96}}), "second Create must not duplicate native targets");
        Require(host.Targets().size() == 1 && host.Targets().front().hwnd == saved,
                "second Create must preserve the live host");
    }
    Require(!IsWindow(saved), "RAII destruction must release the native target");
}

void PlacementEnablesInputWithoutActivationAndRestoresPassThrough() {
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{
        {{0, 0, 640, 480}, 96}}), "Create should succeed");
    HWND hwnd = host.Targets().front().hwnd;
    const LONG_PTR normal = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const LONG_PTR required = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP |
        WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
    Require((normal & required) == required, "normal style must support layered cross-process pass-through");
    BYTE alpha = 0;
    DWORD flags = 0;
    Require(GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) && alpha == 255 && flags == LWA_ALPHA,
            "layered target must retain composition alpha at full global opacity");
    host.SetVisible(true);
    HWND active = GetActiveWindow();
    Require(host.SetPlacementMode(true), "visible target should accept placement mode");
    Require(host.PlacementMode() && !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
            "placement must turn off pass-through");
    Require(GetActiveWindow() == active &&
            SendMessageW(hwnd, WM_MOUSEACTIVATE, 0, MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) == MA_NOACTIVATE,
            "placement must not activate a full-monitor overlay");
    Require(host.SetPlacementMode(false), "placement should turn off");
    Require(!host.PlacementMode() && (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
            "leaving placement must restore pass-through");
}

void RejectedSelectionNeverCapturesTheMouse() {
    std::vector<OverlayEvent> events;
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), [&](const OverlayEvent& event) {
        events.push_back(event);
        return false;
    }, std::vector<OverlayMonitor>{{{-800, -100, 0, 500}, 96}}), "Create should succeed");
    host.SetVisible(true);
    Require(host.SetPlacementMode(true), "placement should start");
    HWND hwnd = host.Targets().front().hwnd;
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 40));
    Require(events.size() == 1 && events.front().type == OverlayEventType::BeginDrag,
            "placement must ask the controller to select a fish before capture");
    Require(events.front().screenPoint.x == -770 && events.front().screenPoint.y == -60,
            "selection callback must use physical screen coordinates");
    Require(!host.Dragging() && GetCapture() != hwnd && host.PlacementMode(),
            "rejecting a selection must leave the mouse uncaptured and placement armed");
    host.Destroy();
}

void AcceptedDragCrossesMonitorCoordinatesWithoutMovingTheHostWindow() {
    std::vector<OverlayEvent> events;
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), [&](const OverlayEvent& event) {
        events.push_back(event);
        return true;
    }, std::vector<OverlayMonitor>{{{-800, -100, 0, 500}, 96}}), "Create should succeed");
    host.SetVisible(true);
    Require(host.SetPlacementMode(true), "placement should start");
    HWND hwnd = host.Targets().front().hwnd;
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 40));
    Require(host.Dragging() && GetCapture() == hwnd, "accepted selection must capture its native target");
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(950, 200));
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(950, 200));
    Require(events.size() == 3 && events[1].type == OverlayEventType::Drag &&
            events[2].type == OverlayEventType::EndDrag && events[2].screenPoint.x == 150 &&
            events[2].screenPoint.y == 100, "captured movement and release must report physical screen points");
    Require(!host.Dragging() && !host.PlacementMode() && GetCapture() != hwnd &&
            (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
            "successful drag must release capture and restore pass-through");
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    Require(rect.left == -800 && rect.top == -100 && rect.right == 0 && rect.bottom == 500,
            "fish dragging must never move the monitor window");
    host.Destroy();
}

void TopologyReconciliationRetainsUnchangedWindowsAndUpdatesDpi() {
    int changes = 0;
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), [&](const OverlayEvent& event) {
        if (event.type == OverlayEventType::TargetsChanged) ++changes;
        return true;
    }, std::vector<OverlayMonitor>{
        {{-800, 0, 0, 600}, 96}, {{0, 0, 800, 600}, 96}}), "Create should succeed");
    HWND left = host.Targets()[0].hwnd;
    HWND right = host.Targets()[1].hwnd;
    host.SetVisible(true);
    const int initialChanges = changes;
    Require(host.ReconcileMonitors(std::vector<OverlayMonitor>{
        {{-800, 0, 0, 600}, 120}, {{0, 0, 1024, 768}, 144}, {{1024, -200, 2304, 824}, 96}}),
        "monitor addition, resizing and DPI changes should reconcile");
    Require(host.Targets().size() == 3 && host.Targets()[0].hwnd == left &&
            host.Targets()[1].hwnd == right && host.Targets()[0].dpi == 120,
            "reconcile should retain live monitor HWNDs and update metadata");
    RECT rect{};
    GetWindowRect(right, &rect);
    Require(rect.right == 1024 && rect.bottom == 768 && changes == initialChanges + 1,
            "topology changes should resize only the changed monitor and notify the renderer");
    HWND added = host.Targets()[2].hwnd;
    Require(IsWindowVisible(added), "new target should respect the host's visible state");
    Require(!host.ReconcileMonitors(std::vector<OverlayMonitor>{{{0, 0, 0, 600}, 96}}),
            "invalid topology should fail");
    Require(host.Targets().size() == 3 && IsWindow(added), "failed reconcile must preserve existing targets");
    Require(host.ReconcileMonitors(std::vector<OverlayMonitor>{{{-800, 0, 0, 600}, 120}}),
            "monitor removal should reconcile");
    Require(host.Targets().size() == 1 && host.Targets().front().hwnd == left &&
            !IsWindow(right) && !IsWindow(added), "removed monitors must release their target HWNDs");
    host.Destroy();
}

void CancellationRestoresPassThroughAndReleasesTheTemporaryEscapeHotkey() {
    std::vector<OverlayEvent> events;
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), [&](const OverlayEvent& event) {
        events.push_back(event);
        return true;
    }, std::vector<OverlayMonitor>{{{0, 0, 640, 480}, 96}}), "Create should succeed");
    HWND hwnd = host.Targets().front().hwnd;
    host.SetVisible(true);
    Require(RegisterHotKey(nullptr, 42, MOD_NOREPEAT, VK_ESCAPE) != FALSE,
            "test should reserve Escape before placement starts");
    Require(!host.SetPlacementMode(true) && !host.PlacementMode() &&
            (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
            "failed Escape registration must leave the overlay in safe pass-through mode");
    UnregisterHotKey(nullptr, 42);
    for (int cause = 0; cause < 5; ++cause) {
        events.clear();
        host.SetVisible(true);
        Require(host.SetPlacementMode(true), "placement should register a temporary Escape hotkey");
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 20));
        if (cause == 0) ReleaseCapture();
        else if (cause == 1) SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
        else if (cause == 2) SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
        else if (cause == 3) host.SetVisible(false);
        else host.SetPlacementMode(false);
        Require(!host.PlacementMode() && !host.Dragging() && GetCapture() != hwnd &&
                (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT),
                "every cancellation path must release capture and restore pass-through");
        Require(events.size() == 2 && events.back().type == OverlayEventType::CancelDrag,
                "each cancelled selection must emit exactly one cancellation callback");
        Require(RegisterHotKey(nullptr, 42, MOD_NOREPEAT, VK_ESCAPE) != FALSE,
                "Escape must be available to other applications after placement ends");
        UnregisterHotKey(nullptr, 42);
    }
    host.Destroy();
}

void NativeDpiChangeUsesTheSafeRendererOrderAndPreservesMonitorGeometry() {
    OverlayHost host;
    bool beforeOldGeometry = false;
    bool afterNewDpi = false;
    std::vector<OverlayEventType> events;
    Require(host.Create(GetModuleHandleW(nullptr), [&](const OverlayEvent& event) {
        events.push_back(event.type);
        if (event.type == OverlayEventType::TargetsChanging) {
            RECT rect{};
            const auto& target = host.Targets().front();
            GetWindowRect(target.hwnd, &rect);
            beforeOldGeometry = target.dpi == 96 && rect.left == -640 && rect.right == 0;
        }
        if (event.type == OverlayEventType::TargetsChanged)
            afterNewDpi = host.Targets().size() == 1 && host.Targets().front().dpi == 144;
        return true;
    }, std::vector<OverlayMonitor>{{{-640, -100, 0, 380}, 96}}), "Create should succeed");
    host.SetVisible(true);
    Require(host.SetPlacementMode(true), "placement should start");
    HWND hwnd = host.Targets().front().hwnd;
    RECT suggested{100, 100, 1060, 820};
    SendMessageW(hwnd, WM_DPICHANGED, MAKELONG(144, 144), reinterpret_cast<LPARAM>(&suggested));
    Require(beforeOldGeometry && afterNewDpi && events.size() == 3 &&
            events[0] == OverlayEventType::CancelDrag && events[1] == OverlayEventType::TargetsChanging &&
            events[2] == OverlayEventType::TargetsChanged,
            "native DPI changes must cancel placement, allow GPU detach, then publish new targets");
    RECT actual{};
    GetWindowRect(hwnd, &actual);
    Require(actual.left == -640 && actual.top == -100 && actual.right == 0 && actual.bottom == 380,
            "DPI changes must keep an overlay on its physical monitor rather than apply app-window geometry");
    events.clear();
    SendMessageW(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(640, 480));
    Require(events.empty(), "unchanged display notifications must not churn targets or GPU resources");
    host.Destroy();
}

void NativeMonitorEnumerationCreatesOnlyHiddenTargetsOnThePrivateDesktop() {
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr)), "real monitor enumeration should create targets");
    Require(!host.Targets().empty(), "native monitor enumeration should expose available screens");
    for (const auto& target : host.Targets())
        Require(IsWindow(target.hwnd) && !IsWindowVisible(target.hwnd) && target.dpi != 0,
                "native monitor targets should be valid, hidden and have a DPI");
}

void NativeHitTestingPassesThroughToAnIndependentProcess() {
    UnderlayProcess underlay;
    HWND underneath = underlay.ReadyWindow();
    DWORD process = 0;
    GetWindowThreadProcessId(underneath, &process);
    Require(process != 0 && process != GetCurrentProcessId(), "underlay must belong to an independent process");
    OverlayHost host;
    Require(host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{{{0, 0, 640, 480}, 96}}),
            "Create should succeed");
    host.SetVisible(true);
    const POINT point{30, 40};
    Require(WindowFromPoint(point) == underneath,
            "normal native hit testing must reach another process through the overlay");
    Require(host.SetPlacementMode(true), "placement should start");
    Require(WindowFromPoint(point) == host.Targets().front().hwnd,
            "placement must expose the overlay as a native hit-test target");
    host.SetPlacementMode(false);
    Require(WindowFromPoint(point) == underneath,
            "placement exit must restore native hit testing to the independent process");
}
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 2 && std::wstring(argv[1]) == L"--underlay") return RunUnderlayProcess();
    const std::wstring name = L"SpinningFishOverlayTests-" + std::to_wstring(GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) {
        std::cerr << "CreateDesktop failed: " << GetLastError() << '\n';
        return 1;
    }
    std::string error;
    std::thread worker([&] {
        try {
            Require(SetThreadDesktop(desktop) != FALSE, "test thread must use private desktop");
            TwoMonitorTargetsPreservePhysicalCoordinates();
            ShowHideKeepsTargetsAndDestructionDoesNotQuitThePump();
            InvalidCreationLeavesNoPartialTargetsAndAllowsRetry();
            PlacementEnablesInputWithoutActivationAndRestoresPassThrough();
            RejectedSelectionNeverCapturesTheMouse();
            AcceptedDragCrossesMonitorCoordinatesWithoutMovingTheHostWindow();
            TopologyReconciliationRetainsUnchangedWindowsAndUpdatesDpi();
            CancellationRestoresPassThroughAndReleasesTheTemporaryEscapeHotkey();
            NativeDpiChangeUsesTheSafeRendererOrderAndPreservesMonitorGeometry();
            NativeMonitorEnumerationCreatesOnlyHiddenTargetsOnThePrivateDesktop();
            NativeHitTestingPassesThroughToAnIndependentProcess();
        } catch (const std::exception& exception) {
            error = exception.what();
        }
    });
    worker.join();
    CloseDesktop(desktop);
    if (!error.empty()) {
        std::cerr << "FAIL: " << error << '\n';
        return 1;
    }
    std::cout << "PASS: OverlayHost native public seam (private desktop)\n";
}
