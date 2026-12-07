#include "sprite_renderer.h"
#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
bool useWarp = true;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Host {
    HWND window = nullptr;
    explicit Host(RECT bounds) {
        window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT |
                                     WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE |
                                     WS_EX_TOOLWINDOW,
                                 L"RendererSmokeHost", L"Private renderer check", WS_POPUP,
                                 bounds.left, bounds.top, bounds.right - bounds.left,
                                 bounds.bottom - bounds.top, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
        require(window != nullptr, "private desktop host creation failed");
        ShowWindow(window, SW_SHOWNOACTIVATE);
    }
    ~Host() { if (window) DestroyWindow(window); }
};

void pixel(const RenderReadback& image, unsigned x, unsigned y,
           std::array<int, 4> expected, const char* message) {
    require(image.bgra.size() == image.width * image.height * 4, "bad readback size");
    require(x < image.width && y < image.height, "pixel outside readback");
    for (unsigned c = 0; c < 4; ++c) {
        if (std::abs(static_cast<int>(image.bgra[(y * image.width + x) * 4 + c]) - expected[c]) > 1) {
            std::cerr << message << " channel " << c << ": got "
                      << static_cast<int>(image.bgra[(y * image.width + x) * 4 + c])
                      << ", expected " << expected[c] << '\n';
            throw std::runtime_error(message);
        }
    }
}

void transparentEmbeddedFrame() {
    const RECT bounds{-160, -90, 0, 70};
    Host host(bounds);
    SpriteRenderer renderer;
    renderer.initialize(GetModuleHandleW(nullptr), {{host.window, bounds, 144}}, {useWarp, true});
    renderer.render({{-150, -80, 60, 120, 0, 0, false}});
    const auto image = renderer.readback(0);
    require(image.width == 160 && image.height == 160, "target physical size was changed by DPI");
    // Independent literals from the shipped first PNG (60x120, straight RGBA):
    // (30,60)=(48,74,95,255); (20,50)=(84,133,92,99).
    pixel(image, 0, 0, {0, 0, 0, 0}, "background must be transparent");
    pixel(image, 40, 70, {95, 74, 48, 255}, "embedded sprite pixel/origin changed");
    pixel(image, 30, 60, {36, 52, 33, 99}, "PNG edge must preserve premultiplied alpha");
}

void reflectionAndVisualOrder() {
    const RECT bounds{0, 0, 160, 160};
    Host host(bounds);
    SpriteRenderer renderer;
    renderer.initialize(GetModuleHandleW(nullptr), {{host.window, bounds, 96}}, {useWarp, true});
    renderer.render({{10, 10, 60, 120, 0, 0, true}});
    pixel(renderer.readback(0), 49, 60, {36, 52, 33, 99}, "mirror must reflect around sprite center");
    renderer.render({{10, 10, 60, 120, 0, 0, false}});
    pixel(renderer.readback(0), 30, 60, {36, 52, 33, 99}, "reflection must reset on later frame");
    renderer.render({{10, 10, 60, 120, 0, 0, false}, {10, 10, 60, 120, 1, 0, false}});
    pixel(renderer.readback(0), 40, 70, {148, 151, 154, 255}, "later sprite must paint on top");
    renderer.render({{10, 10, 60, 120, 1, 0, false}, {10, 10, 60, 120, 0, 0, false}});
    pixel(renderer.readback(0), 40, 70, {95, 74, 48, 255}, "atlas grouping must preserve painter order");
}

void embeddedAnimationsRemainComplete() {
    const RECT bounds{0, 0, 60, 120};
    Host host(bounds);
    SpriteRenderer renderer;
    renderer.initialize(GetModuleHandleW(nullptr), {{host.window, bounds, 96}}, {useWarp, true});
    const auto& animations = renderer.animations();
    require(animations[0].frameCount == 6 && animations[1].frameCount == 12 &&
            animations[2].frameCount == 6, "all three original animation sequences must be retained");
    // Independent center samples from the 24 shipped PNG files, in resource order.
    const std::array<int, 4> expected[] = {
        {95,74,48,255}, {91,76,59,255}, {166,180,176,255},
        {192,206,205,255}, {190,204,203,255}, {183,197,196,255},
        {148,151,154,255}, {148,151,153,255}, {140,143,143,255},
        {73,74,71,255}, {76,77,74,255}, {52,46,42,254},
        {7,8,8,255}, {50,43,42,255}, {126,83,30,255},
        {254,240,228,255}, {197,201,203,255}, {167,167,171,255},
        {95,74,48,255}, {91,76,59,255}, {166,180,176,255},
        {192,206,205,255}, {190,204,203,255}, {183,197,196,255}
    };
    unsigned sample = 0;
    for (unsigned animation = 0; animation < animations.size(); ++animation) {
        require(animations[animation].width == 60 && animations[animation].height == 120,
                "animation dimensions must match original PNGs");
        for (unsigned frame = 0; frame < animations[animation].frameCount; ++frame) {
            renderer.render({{0, 0, 60, 120, animation, frame, false}});
            pixel(renderer.readback(0), 30, 60, expected[sample++], "embedded frame/resource ID changed");
        }
    }
    require(renderer.diagnostics().decodedFrames == 24, "PNG resources must decode exactly once");
    require(renderer.diagnostics().atlasUploads == 1, "frames must share one persistent atlas");
    renderer.render({{0, 0, 60, 120, 2, 0, false}});
    pixel(renderer.readback(0), 26, 20, {25, 25, 87, 255}, "newyear sequence must retain its hat pixels");
}

void targetRebuildHiddenAndDeviceRecovery() {
    const RECT leftBounds{-60, 0, 0, 120}, rightBounds{0, 0, 60, 120};
    Host left(leftBounds), right(rightBounds);
    SpriteRenderer renderer;
    const std::vector<RenderTarget> targets{{left.window, leftBounds, 96}, {right.window, rightBounds, 192}};
    renderer.initialize(GetModuleHandleW(nullptr), targets, {useWarp, true});
    renderer.render({{-30, 0, 60, 120, 0, 0, false}});
    pixel(renderer.readback(0), 59, 60, {106, 70, 22, 255}, "left half of monitor-spanning sprite is missing");
    pixel(renderer.readback(1), 0, 60, {95, 74, 48, 255}, "right half of monitor-spanning sprite is missing");
    const auto beforeHidden = renderer.diagnostics();
    const auto lastImage = renderer.readback(1).bgra;
    renderer.render({}, false);
    require(renderer.diagnostics().presents == beforeHidden.presents &&
            renderer.diagnostics().drawCalls == beforeHidden.drawCalls &&
            renderer.readback(1).bgra == lastImage, "hidden rendering must skip drawing and Present");
    renderer.render({});
    pixel(renderer.readback(0), 59, 60, {0, 0, 0, 0}, "removing sprites must clear old pixels");
    renderer.setTargets({{right.window, {0, 0, 120, 120}, 144}});
    renderer.render({{0, 0, 60, 120, 0, 0, false}});
    require(renderer.readback(0).width == 120 && renderer.diagnostics().targetCount == 1,
            "target topology and resize must replace old backbuffers");
    const auto generation = renderer.diagnostics().deviceGeneration;
    renderer.rebuildDevice();
    renderer.render({{0, 0, 60, 120, 0, 0, false}});
    pixel(renderer.readback(0), 30, 60, {95, 74, 48, 255}, "device rebuild must restore atlas and composition targets");
    require(renderer.diagnostics().deviceGeneration == generation + 1 &&
            renderer.diagnostics().decodedFrames == 24, "device rebuild must retain decoded CPU frames");
    renderer.setTargets({});
    const auto beforeDetached = renderer.diagnostics().presents;
    renderer.render({{0, 0, 60, 120, 0, 0, false}});
    require(renderer.diagnostics().targetCount == 0 && renderer.diagnostics().presents == beforeDetached,
            "no target must mean no Present");
    require(IsWindow(left.window) && IsWindow(right.window), "renderer must never own caller HWNDs");
}

void manySpritesUseOneTargetAndPersistentAtlas() {
    const RECT bounds{0, 0, 60, 120};
    Host host(bounds);
    SpriteRenderer renderer;
    renderer.initialize(GetModuleHandleW(nullptr), {{host.window, bounds, 96}}, {useWarp, true});
    std::vector<RenderSprite> sprites(2048, {0, 0, 60, 120, 0, 0, false});
    const auto before = renderer.diagnostics();
    renderer.render(sprites);
    const auto after = renderer.diagnostics();
    require(after.targetCount == 1 && after.drawCalls == before.drawCalls + 1 &&
            after.submittedSprites == before.submittedSprites + 2048 &&
            after.atlasUploads == before.atlasUploads, "sprite growth must reuse target, atlas and one draw batch");
    pixel(renderer.readback(0), 30, 60, {95, 74, 48, 255}, "large sprite batch must render");
    renderer.render({{0, 0, 60, 120, 1, 0, false}});
    pixel(renderer.readback(0), 30, 60, {148, 151, 154, 255}, "shrinking a batch must not draw stale sprites");
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--hardware") useWarp = false;
    else if (argc != 1) { std::cerr << "Usage: renderer_smoke [--hardware]\n"; return 2; }
    // Never switch desktops and never create any test HWND on the input desktop.
    const std::wstring name = L"FishRendererSmoke-" + std::to_wstring(GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0,
                                   DESKTOP_CREATEWINDOW | DESKTOP_READOBJECTS |
                                       DESKTOP_WRITEOBJECTS | DESKTOP_ENUMERATE, nullptr);
    if (!desktop) { std::cerr << "CreateDesktop failed: " << GetLastError() << '\n'; return 1; }
    std::exception_ptr error;
    std::thread worker([&] {
        try {
            require(SetThreadDesktop(desktop) != FALSE, "SetThreadDesktop failed");
            WNDCLASSW cls{};
            cls.hInstance = GetModuleHandleW(nullptr);
            cls.lpfnWndProc = DefWindowProcW;
            cls.lpszClassName = L"RendererSmokeHost";
            require(RegisterClassW(&cls) != 0, "host class registration failed");
            try {
                transparentEmbeddedFrame();
                reflectionAndVisualOrder();
                embeddedAnimationsRemainComplete();
                targetRebuildHiddenAndDeviceRecovery();
                manySpritesUseOneTargetAndPersistentAtlas();
            }
            catch (...) { UnregisterClassW(cls.lpszClassName, cls.hInstance); throw; }
            UnregisterClassW(cls.lpszClassName, cls.hInstance);
        } catch (...) { error = std::current_exception(); }
    });
    worker.join();
    const BOOL closed = CloseDesktop(desktop);
    try { if (error) std::rethrow_exception(error); require(closed != FALSE, "CloseDesktop failed"); }
    catch (const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
    std::cout << "PASS: renderer pixels, animations, reflection, order, hidden, topology and device rebuild"
              << " on private desktop (" << (useWarp ? "WARP" : "hardware") << ")\n";
    return 0;
}
