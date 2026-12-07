#include "overlay_host.h"
#include "fish_world.h"
#include "sprite_renderer.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
struct Options {
    std::uint32_t samples = 240, warmup = 60, seed = 0x5EED1234;
    bool warp = false, help = false;
};

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Options parseOptions(int argc, char** argv) {
    Options result;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "--warp") result.warp = true;
        else if (flag == "--help") result.help = true;
        else if (flag == "--samples" || flag == "--warmup" || flag == "--seed") {
            if (++i == argc) throw std::invalid_argument(std::string(flag) + " needs an unsigned integer");
            const std::string_view value(argv[i]);
            std::uint32_t number = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || value.empty())
                throw std::invalid_argument(std::string(flag) + " needs an unsigned integer");
            if (flag != "--seed" && (number > 100000 || (flag == "--samples" && number == 0)))
                throw std::invalid_argument(std::string(flag) + " is outside its supported range");
            if (flag == "--samples") result.samples = number;
            else if (flag == "--warmup") result.warmup = number;
            else result.seed = number;
        } else throw std::invalid_argument("unknown option: " + std::string(flag));
    }
    return result;
}

using Clock = std::chrono::steady_clock;
using Microsoft::WRL::ComPtr;
constexpr unsigned Width = 1920, Height = 1080;
constexpr double DeltaSeconds = 1.0 / 60.0;

struct AdapterInfo {
    std::string name;
    UINT vendor = 0, device = 0;
};

void checked(HRESULT status, const char* operation) {
    if (SUCCEEDED(status)) return;
    std::ostringstream error;
    error << operation << " failed (HRESULT 0x" << std::hex << static_cast<unsigned long>(status) << ')';
    throw std::runtime_error(error.str());
}

AdapterInfo defaultAdapter(bool warp) {
    // The renderer uses the same public D3D11 default-adapter selection. Probe
    // once before timing, then release this separate device; no renderer internals.
    ComPtr<ID3D11Device> device;
    checked(D3D11CreateDevice(nullptr, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE,
        nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
        &device, nullptr, nullptr), warp ? "WARP adapter probe" : "hardware adapter probe (no automatic WARP fallback)");
    ComPtr<IDXGIDevice> dxgi;
    checked(device.As(&dxgi), "Get DXGI probe device");
    ComPtr<IDXGIAdapter> adapter;
    checked(dxgi->GetAdapter(&adapter), "Get default adapter");
    DXGI_ADAPTER_DESC description{};
    checked(adapter->GetDesc(&description), "Get adapter description");
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, description.Description, -1, nullptr, 0, nullptr, nullptr);
    require(bytes > 0, "adapter name conversion failed");
    std::string name(static_cast<std::size_t>(bytes), '\0');
    require(WideCharToMultiByte(CP_UTF8, 0, description.Description, -1, name.data(), bytes,
                               nullptr, nullptr) > 0, "adapter name conversion failed");
    name.pop_back();
    return {name, description.VendorId, description.DeviceId};
}

BOOL CALLBACK countWindow(HWND window, LPARAM parameter) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) ++*reinterpret_cast<unsigned*>(parameter);
    return TRUE;
}

unsigned windowCount(HDESK desktop) {
    unsigned count = 0;
    SetLastError(ERROR_SUCCESS);
    const BOOL enumerated = EnumDesktopWindows(desktop, countWindow, reinterpret_cast<LPARAM>(&count));
    const DWORD error = GetLastError();
    // An empty private desktop can return FALSE without a Win32 failure.
    if (!enumerated && error != ERROR_SUCCESS)
        throw std::runtime_error("EnumDesktopWindows failed: " + std::to_string(error));
    return count;
}

void pumpMessages() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        require(message.message != WM_QUIT, "unexpected WM_QUIT during benchmark");
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

fish::FishWorld makeWorld(unsigned count, std::uint32_t seed,
                          const std::array<AnimationMetadata, 3>& metadata) {
    auto animations = fish::DefaultAnimations();
    for (unsigned i = 0; i < metadata.size(); ++i) {
        animations[i].frameCount = metadata[i].frameCount;
        animations[i].width = metadata[i].width;
        animations[i].height = metadata[i].height;
    }
    fish::FishWorld world({{0, 0, Width, Height}}, animations);
    std::mt19937 random(seed);
    // Raw mt19937 values, rather than library-specific real distributions, make
    // layout repeatable. All full-size 60x120 sprites remain inside the target.
    for (unsigned i = 1; i < count; ++i) {
        fish::FishSpawn spawn;
        spawn.animation = static_cast<fish::AnimationKind>(i % 3);
        spawn.position = fish::Point{static_cast<double>(random() % (Width - 60 + 1)),
                                     static_cast<double>(random() % (Height - 120 + 1))};
        spawn.base = spawn.position;
        spawn.velocity = {120.0 + (random() % 1200) / 10.0, 90.0 + (random() % 1000) / 10.0};
        if (random() & 1) spawn.velocity.x = -spawn.velocity.x;
        if (random() & 1) spawn.velocity.y = -spawn.velocity.y;
        world.AddFish(spawn);
    }
    world.SetFlying(true);
    return world;
}

void prepareSprites(const fish::FishWorld& world,
                    const std::array<AnimationMetadata, 3>& animations,
                    std::vector<RenderSprite>& sprites) {
    sprites.clear();
    for (const auto& state : world.Fish()) {
        const auto animation = static_cast<unsigned>(state.animation);
        const auto& metadata = animations.at(animation);
        sprites.push_back({static_cast<float>(state.position.x), static_cast<float>(state.position.y),
            static_cast<float>(metadata.width), static_cast<float>(metadata.height),
            animation, state.frame, state.facingLeft});
    }
}

struct Sample { double update, prepare, submission, aggregate; };
struct Summary { double median, p95; };

Summary summarize(std::vector<double> values) {
    require(!values.empty(), "no measured frames");
    std::sort(values.begin(), values.end());
    const auto middle = values.size() / 2;
    const double median = values.size() % 2 ? values[middle] : (values[middle - 1] + values[middle]) / 2;
    return {median, values[(values.size() * 95 + 99) / 100 - 1]};
}

double milliseconds(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

struct Result {
    unsigned fish = 0, windows = 0, nativeWindows = 0;
    AdapterInfo adapter;
    RendererDiagnostics diagnostics;
    std::uint64_t measuredPresents = 0, measuredSprites = 0;
    Summary update{}, prepare{}, submission{}, aggregate{};
};

Result measure(unsigned count, const Options& options, OverlayHost& host, HWND persistentWindow,
               SpriteRenderer& renderer, HDESK desktop, unsigned nativeWindows, const AdapterInfo& adapter,
               std::vector<RenderSprite>& sprites) {
    auto world = makeWorld(count, options.seed, renderer.animations());
    require(world.Fish().size() == count, "world fish count differs from requested workload");
    std::vector<Sample> samples;
    samples.reserve(options.samples);
    const auto beforeWarmup = renderer.diagnostics();
    std::cerr << (options.warp ? "WARP" : "hardware") << ": " << count << " fish, "
              << options.warmup << " warmup + " << options.samples << " measured frames\n";
    for (std::uint32_t frame = 0; frame < options.warmup; ++frame) {
        pumpMessages();
        world.Update(DeltaSeconds);
        prepareSprites(world, renderer.animations(), sprites);
        renderer.render(sprites);
    }
    const auto beforeSamples = renderer.diagnostics();
    require(beforeSamples.presents - beforeWarmup.presents == options.warmup &&
            beforeSamples.submittedSprites - beforeWarmup.submittedSprites ==
                static_cast<std::uint64_t>(options.warmup) * count,
            "warmup must render exactly the requested frames and sprites");
    for (std::uint32_t frame = 0; frame < options.samples; ++frame) {
        pumpMessages();
        // Only these four clock reads are on the timing path. There is no
        // readback, query, Flush, diagnostic snapshot, logging or message pump.
        const auto start = Clock::now();
        world.Update(DeltaSeconds);
        const auto updated = Clock::now();
        prepareSprites(world, renderer.animations(), sprites);
        const auto prepared = Clock::now();
        renderer.render(sprites);
        const auto submitted = Clock::now();
        samples.push_back({milliseconds(start, updated), milliseconds(updated, prepared),
                           milliseconds(prepared, submitted), milliseconds(start, submitted)});
        require(host.Targets().size() == 1 && host.Targets().front().hwnd == persistentWindow &&
                IsWindow(persistentWindow) && sprites.size() == count,
                "fish growth must retain one persistent overlay HWND and the full sprite list");
        if ((frame + 1) % (std::max)(1u, options.samples / 4) == 0)
            std::cerr << "  " << count << " fish: " << frame + 1 << '/' << options.samples << " samples\n";
    }
    const auto after = renderer.diagnostics();
    require(after.presents - beforeSamples.presents == options.samples &&
            after.submittedSprites - beforeSamples.submittedSprites ==
                static_cast<std::uint64_t>(options.samples) * count &&
            after.drawCalls - beforeSamples.drawCalls == options.samples,
            "measured frames must each submit every fish in one batch and one Present");
    require(after.targetCount == 1 && after.decodedFrames == 24 && after.atlasUploads == 1 &&
            after.deviceGeneration == 1 && after.warp == options.warp,
            "workload growth must retain one target, 24 decoded frames and one atlas/device generation");
    require(windowCount(desktop) == nativeWindows, "native HWND count grew with the fish workload");
    RECT client{};
    require(GetClientRect(persistentWindow, &client) && client.right == Width && client.bottom == Height,
            "overlay client resolution changed");
    std::vector<double> updates, preparations, submissions, aggregates;
    for (const auto& sample : samples) {
        updates.push_back(sample.update);
        preparations.push_back(sample.prepare);
        submissions.push_back(sample.submission);
        aggregates.push_back(sample.aggregate);
    }
    return {count, 1, nativeWindows, adapter, after, after.presents - beforeSamples.presents,
            after.submittedSprites - beforeSamples.submittedSprites,
            summarize(std::move(updates)), summarize(std::move(preparations)),
            summarize(std::move(submissions)), summarize(std::move(aggregates))};
}

std::vector<Result> runBenchmark(const Options& options, HDESK desktop) {
    const auto adapter = defaultAdapter(options.warp);
    std::vector<Result> results;
    {
        OverlayHost host;
        require(host.Create(GetModuleHandleW(nullptr), {}, std::vector<OverlayMonitor>{{{0, 0, Width, Height}, 96}}),
                "private desktop overlay creation failed");
        require(host.Targets().size() == 1, "benchmark requires one persistent overlay HWND");
        const auto target = host.Targets().front();
        SpriteRenderer renderer;
        renderer.initialize(GetModuleHandleW(nullptr), {{target.hwnd, target.bounds, 96}}, {options.warp, false});
        host.SetVisible(true); // This desktop is never the user's input desktop.
        // Windows also creates a hidden per-thread Default IME window. Count it
        // separately, then require the ENTIRE process HWND count to stay fixed.
        const unsigned nativeWindows = windowCount(desktop);
        require(nativeWindows >= 1, "overlay HWND is missing from native enumeration");
        std::vector<RenderSprite> sprites;
        sprites.reserve(5000);
        for (const unsigned count : {100u, 300u, 1000u, 5000u})
            results.push_back(measure(count, options, host, target.hwnd, renderer, desktop,
                                      nativeWindows, adapter, sprites));
        renderer.setTargets({}); // Detach composition before destroying borrowed HWNDs.
        host.Destroy();
    }
    require(windowCount(desktop) == 0, "benchmark leaked native windows");
    return results;
}

std::string csvQuote(const std::string& value) {
    std::string result = "\"";
    for (const char c : value) { if (c == '"') result += '"'; result += c; }
    return result + '"';
}

void printResults(const std::vector<Result>& results, const Options& options) {
    std::cout << "fish,width,height,mode,default_adapter_probe,vendor_id,device_id,seed,dt_seconds,"
        "warmup_frames,samples,overlay_hwnds,process_desktop_hwnds,decoded_frames,atlas_uploads,device_generation,measured_presents,"
        "measured_sprites,update_median_ms,update_p95_ms,prepare_median_ms,prepare_p95_ms,"
        "submission_median_ms,submission_p95_ms,aggregate_median_ms,aggregate_p95_ms,"
        "readback,desktop,build_mode,msvc_version,clock\n";
    std::cout << std::fixed << std::setprecision(6);
    for (const auto& result : results) {
        const auto& stats = result.diagnostics;
        std::cout << result.fish << ',' << Width << ',' << Height << ',' << (options.warp ? "WARP" : "hardware")
            << ',' << csvQuote(result.adapter.name) << ',' << result.adapter.vendor << ',' << result.adapter.device
            << ',' << options.seed << ',' << std::setprecision(10) << DeltaSeconds << std::setprecision(6)
            << ',' << options.warmup << ',' << options.samples << ',' << result.windows << ',' << result.nativeWindows
            << ',' << stats.decodedFrames
            << ',' << stats.atlasUploads << ',' << stats.deviceGeneration << ',' << result.measuredPresents
            << ',' << result.measuredSprites << ',' << result.update.median << ',' << result.update.p95
            << ',' << result.prepare.median << ',' << result.prepare.p95 << ',' << result.submission.median
            << ',' << result.submission.p95 << ',' << result.aggregate.median << ',' << result.aggregate.p95
            << ",false,private,";
#ifdef NDEBUG
        std::cout << "release";
#else
        std::cout << "debug";
#endif
        std::cout << ',' << _MSC_VER << ",steady_clock\n";
    }
}

std::vector<Result> onPrivateDesktop(const Options& options) {
    const std::wstring name = L"FishPerformance-" + std::to_wstring(GetCurrentProcessId());
    const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0,
        DESKTOP_CREATEWINDOW | DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_ENUMERATE, nullptr);
    require(desktop != nullptr, "CreateDesktop failed");
    std::vector<Result> results;
    std::exception_ptr failure;
    try {
        std::thread worker([&] {
            const HDESK previous = GetThreadDesktop(GetCurrentThreadId());
            bool attached = false;
            DPI_AWARENESS_CONTEXT previousDpi = nullptr;
            try {
                require(previous != nullptr, "GetThreadDesktop failed");
                require(SetThreadDesktop(desktop) != FALSE, "SetThreadDesktop failed");
                attached = true;
                previousDpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                require(previousDpi != nullptr, "SetThreadDpiAwarenessContext failed");
                results = runBenchmark(options, desktop);
            } catch (...) { failure = std::current_exception(); }
            if (previousDpi) SetThreadDpiAwarenessContext(previousDpi);
            if (attached && !SetThreadDesktop(previous) && !failure)
                failure = std::make_exception_ptr(std::runtime_error("restoring worker desktop failed"));
        });
        worker.join();
    } catch (...) {
        CloseDesktop(desktop);
        throw;
    }
    const BOOL closed = CloseDesktop(desktop);
    if (failure) std::rethrow_exception(failure);
    require(closed != FALSE, "CloseDesktop failed after worker detached");
    return results;
}
} // namespace

int main(int argc, char** argv) {
    Options options;
    try { options = parseOptions(argc, argv); }
    catch (const std::invalid_argument& error) {
        std::cerr << "Usage error: " << error.what() << '\n';
        return 2;
    }
    if (options.help) {
        std::cout << "Usage: performance_benchmark [--samples 1..100000] [--warmup 0..100000]\n"
                     "                             [--seed 0..4294967295] [--warp] [--help]\n"
                     "Defaults: 240 samples, 60 warmup frames, seed 1592594996, hardware.\n"
                     "CSV stdout; progress/errors stderr. Private desktop, one 1920x1080 overlay.\n";
        return 0;
    }
    try { printResults(onPrivateDesktop(options), options); }
    catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
