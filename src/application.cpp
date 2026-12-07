#include "application.h"
#include "resources.h"
#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace fish {
namespace {
constexpr wchar_t ControllerClass[] = L"SpinningFish.Controller";
constexpr UINT TrayMessage = WM_APP + 1;
constexpr UINT FirstCommand = 1001;
constexpr UINT_PTR MenuTimer = 1;
using Clock = std::chrono::steady_clock;

std::runtime_error nativeError(const char* operation, DWORD error = GetLastError()) {
    return std::runtime_error(std::string(operation) + " (Win32 " + std::to_string(error) + ")");
}

// The frame deadline wakes the UI without changing the system timer period.
// Windows 10 1703 lacks the high-resolution flag; use its ordinary one-shot
// timer there (the OS may round its deadline). Neither path queues old frames.
class FrameWait {
public:
    FrameWait() {
        constexpr DWORD highResolution = 0x00000002;
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, highResolution, TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!timer_ && (GetLastError() == ERROR_INVALID_PARAMETER || GetLastError() == ERROR_NOT_SUPPORTED))
            timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (!timer_) throw nativeError("Cannot create application frame timer");
    }
    ~FrameWait() { CloseHandle(timer_); }
    FrameWait(const FrameWait&) = delete;
    FrameWait& operator=(const FrameWait&) = delete;
    void until(Clock::time_point deadline) {
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero()) return;
        using TimerUnits = std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>;
        LARGE_INTEGER due{};
        due.QuadPart = -std::chrono::ceil<TimerUnits>(remaining).count();
        if (!SetWaitableTimerEx(timer_, &due, 0, nullptr, nullptr, nullptr, 0))
            throw nativeError("Cannot arm application frame timer");
        if (MsgWaitForMultipleObjectsEx(1, &timer_, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED)
            throw nativeError("Application frame wait failed");
    }
private:
    HANDLE timer_ = nullptr;
};
void ensureAutostart() {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                                     0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) throw nativeError("Cannot open startup registry key", status);
    struct CloseKey { HKEY key; ~CloseKey() { RegCloseKey(key); } } close{key};
    status = RegQueryValueExW(key, L"SpiningFish", nullptr, nullptr, nullptr, nullptr);
    if (status == ERROR_SUCCESS) return;
    if (status != ERROR_FILE_NOT_FOUND) throw nativeError("Cannot query startup registry value", status);
    std::vector<wchar_t> path(32768);
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (size == 0 || size >= path.size()) throw nativeError("Cannot resolve application path");
    const std::wstring quoted = L"\"" + std::wstring(path.data(), size) + L"\"";
    status = RegSetValueExW(key, L"SpiningFish", 0, REG_SZ, reinterpret_cast<const BYTE*>(quoted.c_str()),
                           static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
    if (status != ERROR_SUCCESS) throw nativeError("Cannot write startup registry value", status);
}
std::vector<RenderTarget> renderTargets(const OverlayHost& host) {
    std::vector<RenderTarget> result;
    for (const auto& target : host.Targets())
        result.push_back({target.hwnd, target.bounds, static_cast<float>(target.dpi)});
    return result;
}
std::vector<WorldRect> worldMonitors(const OverlayHost& host) {
    std::vector<WorldRect> result;
    for (const auto& target : host.Targets())
        result.push_back({static_cast<double>(target.bounds.left), static_cast<double>(target.bounds.top),
                          static_cast<double>(target.bounds.right), static_cast<double>(target.bounds.bottom)});
    return result;
}
}

struct Application::Impl {
    OverlayHost host;
    std::unique_ptr<SpriteRenderer> renderer;
    std::unique_ptr<FishWorld> world;
    bool initialized = false;
    bool rendererReady = false;
    bool selectedFlying = false;
    bool running = false;
    bool dirty = true;
    bool reschedule = true;
    bool shuttingDown = false;
    std::exception_ptr callbackFailure;
    HINSTANCE instance = nullptr;
    HWND controller = nullptr;
    NOTIFYICONDATAW tray{};
    bool trayAdded = false;
    bool trayRequested = false;
    bool menuTimerActive = false;
    Clock::time_point previousTick{}, nextTick{};
    UINT taskbarCreated = 0;
    std::mt19937 random{std::random_device{}()};
    std::vector<RenderSprite> sprites;

    void recordFailure() noexcept {
        if (!callbackFailure) callbackFailure = std::current_exception();
        running = false;
    }
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        try {
            if (self) {
                if (message == WM_CLOSE) { self->execute(ApplicationCommand::Exit); return 0; }
                if (message == WM_COMMAND && LOWORD(wparam) >= FirstCommand &&
                    LOWORD(wparam) <= FirstCommand + static_cast<UINT>(ApplicationCommand::Exit)) {
                    self->execute(static_cast<ApplicationCommand>(LOWORD(wparam) - FirstCommand));
                    return 0;
                }
                if (message == TrayMessage) {
                    if (LOWORD(lparam) == WM_RBUTTONUP || LOWORD(lparam) == WM_CONTEXTMENU)
                        self->showTrayMenu();
                    return 0;
                }
                if (message == WM_TIMER && wparam == MenuTimer && self->menuTimerActive) {
                    self->sampleTick();
                    return 0;
                }
                if (self->taskbarCreated != 0 && message == self->taskbarCreated && self->trayRequested) {
                    self->trayAdded = false;
                    self->addTray();
                    return 0;
                }
            }
        } catch (...) {
            if (self) {
                self->recordFailure();
                if (self->menuTimerActive) EndMenu();
            }
            return 0;
        }
        if (message == WM_NCDESTROY) SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
    void createController(HINSTANCE applicationInstance) {
        instance = applicationInstance;
        WNDCLASSEXW cls{sizeof(WNDCLASSEXW)};
        cls.lpfnWndProc = WindowProc;
        cls.hInstance = instance;
        cls.lpszClassName = ControllerClass;
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw nativeError("Cannot register application controller");
        controller = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ControllerClass, L"Spinning Fish",
                                      WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
        if (!controller) throw nativeError("Cannot create application controller");
        taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    }
    void addTray() {
        tray = {};
        tray.cbSize = sizeof(tray);
        tray.hWnd = controller;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        tray.uCallbackMessage = TrayMessage;
        tray.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(TRAY_ICON));
        if (!tray.hIcon) tray.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        lstrcpynW(tray.szTip, L"Spinning Fish", ARRAYSIZE(tray.szTip));
        if (!Shell_NotifyIconW(NIM_ADD, &tray)) throw nativeError("Cannot add notification area icon");
        trayAdded = true;
    }
    void showTrayMenu() {
        POINT cursor{};
        if (!GetCursorPos(&cursor)) throw nativeError("Cannot query cursor position");
        showTrayMenu(cursor);
    }
    void showTrayMenu(POINT cursor) {
        HMENU menu = CreatePopupMenu();
        if (!menu) throw nativeError("Cannot create tray menu");
        struct CloseMenu { HMENU menu; ~CloseMenu() { DestroyMenu(menu); } } close{menu};
        const auto append = [&](ApplicationCommand command, const wchar_t* text) {
            if (GetMenuItemCount(menu) > 0) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            if (!AppendMenuW(menu, MF_STRING, FirstCommand + static_cast<UINT>(command), text))
                throw nativeError("Cannot append tray command");
        };
        append(ApplicationCommand::TogglePause, world->AnimationPaused() ? L"Танцуем" : L"Пауза");
        append(ApplicationCommand::ToggleFlight, selectedFlying ? L"В угол" : L"Летать");
        append(world->Hidden() ? ApplicationCommand::Show : ApplicationCommand::Hide,
               world->Hidden() ? L"Показать" : L"Скрыть");
        append(ApplicationCommand::Place, L"Место");
        append(ApplicationCommand::AddFish, L"ДОБАВИТЬ СЕЛЁДКУ");
        append(ApplicationCommand::LeaveOne, L"Оставить одну");
        append(ApplicationCommand::Exit, L"Выход");
        // TrackPopupMenu owns a nested message loop. A temporary window timer
        // lets that loop use the same elapsed-time sampler as Run.
        if (!SetTimer(controller, MenuTimer, 16, nullptr))
            throw nativeError("Cannot schedule animation during tray menu");
        menuTimerActive = true;
        struct StopMenuTimer {
            Impl& self;
            ~StopMenuTimer() { KillTimer(self.controller, MenuTimer); self.menuTimerActive = false; }
        } stopTimer{*this};
        SetForegroundWindow(controller);
        const UINT selected = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                                            cursor.x, cursor.y, 0, controller, nullptr);
        PostMessageW(controller, WM_NULL, 0, 0);
        checkFailure();
        if (selected) execute(static_cast<ApplicationCommand>(selected - FirstCommand));
    }

    void draw() {
        if (world->Hidden() || host.Targets().empty()) return;
        bool changed = dirty || sprites.size() != world->Fish().size();
        sprites.resize(world->Fish().size());
        for (std::size_t index = 0; index < sprites.size(); ++index) {
            const auto& state = world->Fish()[index];
            const auto animation = static_cast<unsigned>(state.animation);
            const auto& metadata = renderer->animations()[animation];
            RenderSprite next{static_cast<float>(state.position.x), static_cast<float>(state.position.y),
                              static_cast<float>(metadata.width), static_cast<float>(metadata.height),
                              animation, state.frame, state.facingLeft};
            const auto& old = sprites[index];
            changed = changed || next.x != old.x || next.y != old.y || next.width != old.width ||
                      next.height != old.height || next.animation != old.animation ||
                      next.frame != old.frame || next.mirror != old.mirror;
            sprites[index] = next;
        }
        if (changed) renderer->render(sprites);
        dirty = false;
    }
    void checkInitialized() const {
        if (!initialized) throw std::logic_error("Application is not initialized");
        checkFailure();
    }
    void checkFailure() const {
        if (callbackFailure) std::rethrow_exception(callbackFailure);
    }
    bool overlayEvent(const OverlayEvent& event) noexcept {
        try {
            if (!world) return false;
            const Point point{static_cast<double>(event.screenPoint.x), static_cast<double>(event.screenPoint.y)};
            switch (event.type) {
            case OverlayEventType::BeginDrag:
                return world->BeginDrag(point);
            case OverlayEventType::Drag:
                world->DragTo(point);
                break;
            case OverlayEventType::EndDrag:
                world->DragTo(point);
                world->EndPlacement();
                break;
            case OverlayEventType::CancelDrag:
                world->EndPlacement(false);
                break;
            case OverlayEventType::TargetsChanging:
                if (rendererReady && !shuttingDown) renderer->setTargets({});
                return false;
            case OverlayEventType::TargetsChanged:
                if (!shuttingDown) {
                    world->SetMonitors(worldMonitors(host));
                    if (rendererReady) renderer->setTargets(renderTargets(host));
                    dirty = true;
                }
                break;
            }
            if (!shuttingDown) draw();
        } catch (...) {
            recordFailure();
        }
        return false;
    }
    void execute(ApplicationCommand command) {
        checkInitialized();
        reschedule = true;
        switch (command) {
        case ApplicationCommand::TogglePause:
            world->SetAnimationPaused(!world->AnimationPaused());
            break;
        case ApplicationCommand::ToggleFlight:
            selectedFlying = !selectedFlying;
            world->SetFlying(selectedFlying);
            break;
        case ApplicationCommand::Hide:
            world->SetHidden(true);
            host.SetVisible(false);
            break;
        case ApplicationCommand::Show:
            world->SetHidden(false);
            dirty = true;
            draw(); // Prepare the latest scene before revealing its HWNDs.
            host.SetVisible(true);
            break;
        case ApplicationCommand::AddFish: {
            FishSpawn spawn;
            const int type = std::uniform_int_distribution<int>(1, 5)(random);
            spawn.animation = type == 1 ? AnimationKind::NewYear :
                              type == 2 ? AnimationKind::Idle : AnimationKind::Walk;
            if (!host.Targets().empty()) {
                const auto& target = host.Targets()[std::uniform_int_distribution<std::size_t>(
                    0, host.Targets().size() - 1)(random)];
                const auto& metadata = renderer->animations()[static_cast<unsigned>(spawn.animation)];
                spawn.base = Point{
                    std::uniform_real_distribution<double>(target.bounds.left,
                        std::max<double>(target.bounds.left, static_cast<double>(target.bounds.right) - metadata.width))(random),
                    std::uniform_real_distribution<double>(target.bounds.top,
                        std::max<double>(target.bounds.top, static_cast<double>(target.bounds.bottom) - metadata.height))(random)};
                spawn.position = spawn.base;
            }
            spawn.velocity = {std::uniform_real_distribution<double>(93.75, 281.25)(random),
                              std::uniform_real_distribution<double>(93.75, 281.25)(random)};
            world->AddFish(spawn);
            break;
        }
        case ApplicationCommand::LeaveOne:
            host.SetPlacementMode(false);
            world->LeaveOne();
            break;
        case ApplicationCommand::Exit:
            running = false;
            break;
        case ApplicationCommand::Place:
            if (!world->Hidden()) {
                host.SetPlacementMode(false);
                world->BeginPlacement();
                if (!host.SetPlacementMode(true)) {
                    world->EndPlacement(false);
                    throw std::runtime_error("Cannot enter placement (Escape hotkey or native input is unavailable)");
                }
            }
            break;
        }
        checkFailure();
        draw();
    }
    void tick(double elapsedSeconds, double idleSeconds) {
        checkInitialized();
        if (!std::isfinite(elapsedSeconds) || elapsedSeconds < 0 || !std::isfinite(idleSeconds) || idleSeconds < 0)
            throw std::invalid_argument("Tick requires finite non-negative elapsed and idle seconds");
        world->SetInactivity(idleSeconds);
        world->Update(elapsedSeconds);
        draw();
    }
    void sampleTick() {
        const auto now = Clock::now();
        if (reschedule) nextTick = now;
        if (now < nextTick) return;
        LASTINPUTINFO input{sizeof(input)};
        double idle = 0;
        if (GetLastInputInfo(&input)) idle = static_cast<DWORD>(GetTickCount() - input.dwTime) / 1000.0;
        tick(std::chrono::duration<double>(now - previousTick).count(), idle);
        reschedule = false;
        previousTick = now;
        const auto interval = world->Hidden() ? std::chrono::milliseconds(250) :
            world->Flying() ? std::chrono::milliseconds(16) :
            world->AnimationPaused() ? std::chrono::milliseconds(1000) : std::chrono::milliseconds(100);
        nextTick = now + interval;
    }
    void shutdown() noexcept {
        shuttingDown = true;
        trayRequested = false;
        if (trayAdded) Shell_NotifyIconW(NIM_DELETE, &tray);
        trayAdded = false;
        if (menuTimerActive) KillTimer(controller, MenuTimer);
        menuTimerActive = false;
        rendererReady = false;
        try { if (initialized) renderer->setTargets({}); } catch (...) {}
        host.Destroy();
        if (controller) DestroyWindow(controller);
        controller = nullptr;
        renderer.reset();
        world.reset();
        initialized = false;
        running = false;
        sprites.clear();
        callbackFailure = nullptr;
    }
};

Application::Application() : impl_(std::make_unique<Impl>()) {}
Application::~Application() { Shutdown(); }
void Application::Initialize(HINSTANCE instance, ApplicationOptions options) {
    if (impl_->initialized) throw std::logic_error("Application already initialized");
    try {
        impl_->shuttingDown = false;
        if (!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) &&
            !SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            throw nativeError("Per-monitor v2 DPI awareness is required");
        impl_->createController(instance);
        if (!impl_->host.Create(instance, [this](const OverlayEvent& event) { return impl_->overlayEvent(event); },
                                std::move(options.monitors)))
            throw std::runtime_error("Cannot create monitor overlays");
        impl_->renderer = std::make_unique<SpriteRenderer>();
        impl_->renderer->initialize(instance, renderTargets(impl_->host), options.renderer);
        impl_->rendererReady = true;
        impl_->initialized = true;
        impl_->running = true;
        impl_->selectedFlying = false;
        impl_->dirty = true;
        impl_->reschedule = true;
        auto definitions = DefaultAnimations();
        for (unsigned index = 0; index < definitions.size(); ++index) {
            const auto& metadata = impl_->renderer->animations()[index];
            definitions[index].frameCount = metadata.frameCount;
            definitions[index].width = metadata.width;
            definitions[index].height = metadata.height;
        }
        impl_->world = std::make_unique<FishWorld>(worldMonitors(impl_->host), definitions);
        impl_->draw();
        impl_->host.SetVisible(true);
        impl_->trayRequested = options.tray;
        if (options.tray) impl_->addTray();
        if (options.autostart) ensureAutostart();
        impl_->previousTick = impl_->nextTick = Clock::now();
    } catch (...) { Shutdown(); throw; }
}
ApplicationSnapshot Application::Snapshot() const {
    ApplicationSnapshot result;
    result.initialized = impl_->initialized;
    result.visible = impl_->host.Visible();
    result.targets = impl_->host.Targets();
    result.running = impl_->running;
    result.controllerWindow = impl_->controller;
    result.selectedFlying = impl_->selectedFlying;
    if (impl_->world) {
        result.fish = impl_->world->Fish();
        result.animationPaused = impl_->world->AnimationPaused();
        result.effectiveFlying = impl_->world->Flying();
        result.placement = impl_->world->PlacementMode();
        result.dragging = impl_->host.Dragging();
    }
    if (impl_->rendererReady) result.renderer = impl_->renderer->diagnostics();
    return result;
}
void Application::Shutdown() noexcept { impl_->shutdown(); }
void Application::Execute(ApplicationCommand command) { impl_->execute(command); }
void Application::ShowTrayMenu(POINT screenPoint) {
    impl_->checkInitialized(); impl_->showTrayMenu(screenPoint); impl_->checkFailure();
}
void Application::Tick(double elapsedSeconds, double idleSeconds) { impl_->tick(elapsedSeconds, idleSeconds); }
void Application::Run() {
    impl_->checkInitialized();
    FrameWait wait;
    while (impl_->running) {
        const auto messageStart = Clock::now();
        MSG message{};
        for (unsigned count = 0; count < 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++count) {
            if (message.message == WM_QUIT) { impl_->running = false; break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
            if (!impl_->running || Clock::now() - messageStart >= std::chrono::milliseconds(2)) break;
        }
        impl_->checkFailure();
        if (!impl_->running) break;
        impl_->sampleTick();
        wait.until(impl_->nextTick);
    }
    impl_->checkFailure();
}
void Application::ReconcileMonitors(std::optional<std::vector<OverlayMonitor>> monitors) {
    impl_->checkInitialized();
    const bool success = impl_->host.ReconcileMonitors(std::move(monitors));
    impl_->checkFailure();
    if (!success) throw std::runtime_error("Cannot reconcile monitor overlays");
}
void Application::RebuildDevice() {
    impl_->checkInitialized();
    impl_->renderer->rebuildDevice();
    impl_->dirty = true;
    impl_->draw();
}
RenderReadback Application::Readback(unsigned targetIndex) const {
    impl_->checkInitialized();
    return impl_->renderer->readback(targetIndex);
}
}
