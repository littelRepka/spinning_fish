#include "sprite_renderer.h"
#include "resources.h"
#include <d3d11.h>
#include <d2d1_3.h>
#include <d2d1_1helper.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cmath>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace {
class GraphicsError : public std::runtime_error {
public:
    HRESULT result;
    GraphicsError(const char* operation, HRESULT hr)
        : std::runtime_error(message(operation, hr)), result(hr) {}
private:
    static std::string message(const char* operation, HRESULT hr) {
        std::ostringstream text;
        text << operation << " failed (HRESULT 0x" << std::hex << std::uppercase
             << static_cast<unsigned long>(hr) << ')';
        return text.str();
    }
};

void checked(HRESULT hr, const char* operation) {
    if (FAILED(hr)) throw GraphicsError(operation, hr);
}

bool deviceLost(HRESULT hr) {
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG || hr == D2DERR_RECREATE_TARGET;
}

void validateTargets(const std::vector<RenderTarget>& targets) {
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& t = targets[i];
        const auto width = static_cast<long long>(t.bounds.right) - t.bounds.left;
        const auto height = static_cast<long long>(t.bounds.bottom) - t.bounds.top;
        if (!IsWindow(t.window) || width <= 0 || height <= 0 ||
            width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            !std::isfinite(t.dpi) || t.dpi <= 0)
            throw std::invalid_argument("RenderTarget requires a live HWND, nonzero physical bounds and DPI");
        for (std::size_t j = 0; j < i; ++j)
            if (targets[j].window == t.window)
                throw std::invalid_argument("RenderTarget HWND must be unique");
    }
}
} // namespace

struct SpriteRenderer::Impl {
    static constexpr unsigned frameWidth = 60, frameHeight = 120;
    static constexpr unsigned cellWidth = frameWidth + 2, cellHeight = frameHeight + 2;
    static constexpr unsigned atlasWidth = cellWidth * 6, atlasHeight = cellHeight * 4;

    struct TargetGpu {
        ComPtr<IDXGISwapChain1> swapchain;
        ComPtr<ID3D11Texture2D> backbuffer, capture;
        ComPtr<ID2D1Bitmap1> bitmap;
        ComPtr<ID2D1SpriteBatch> batch;
        ComPtr<IDCompositionTarget> compositionTarget;
        ComPtr<IDCompositionVisual> visual;
        bool captured = false;
        bool hasTransforms = false;
    };

    HINSTANCE instance = nullptr;
    RendererOptions options{};
    RendererDiagnostics stats{};
    std::array<AnimationMetadata, 3> metadata{};
    std::array<std::vector<D2D1_RECT_U>, 3> frames;
    std::vector<std::uint8_t> atlasPixels;
    std::vector<RenderTarget> targetDescriptions;
    std::vector<TargetGpu> targets;
    std::vector<D2D1_RECT_F> destinations;
    std::vector<D2D1_RECT_U> sources;
    std::vector<D2D1_MATRIX_3X2_F> transforms;
    bool comInitialized = false, initialized = false;
    ComPtr<ID3D11Device> d3d;
    ComPtr<ID3D11DeviceContext> immediate;
    ComPtr<IDXGIFactory2> dxgiFactory;
    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDevice;
    ComPtr<ID2D1DeviceContext3> context;
    ComPtr<ID2D1Bitmap1> atlas;
    ComPtr<IDCompositionDevice> composition;

    ~Impl() {
        releaseGpu();
        if (comInitialized) CoUninitialize();
    }

    void requireInitialized() const {
        if (!initialized) throw std::logic_error("SpriteRenderer must be initialized first");
    }

    void decodeAtlas() {
        ComPtr<IWICImagingFactory> factory;
        checked(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(&factory)), "Create WIC factory");
        constexpr unsigned counts[] = {IDR_FRAME_COUNT, IDR_FRAME_2_COUNT, IDR_NEW_YEAR_COUNT};
        constexpr unsigned firstIds[] = {IDR_FRAME_FIRST, IDR_FRAME_2_FIRST, IDR_NEW_YEAR_FIRST};
        atlasPixels.assign(atlasWidth * atlasHeight * 4, 0);
        unsigned index = 0;
        for (unsigned animation = 0; animation < 3; ++animation) {
            metadata[animation] = {counts[animation], frameWidth, frameHeight};
            frames[animation].clear();
            for (unsigned frame = 0; frame < counts[animation]; ++frame, ++index) {
                const unsigned resourceId = firstIds[animation] + frame;
                HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
                if (!resource) throw GraphicsError("Find embedded PNG", HRESULT_FROM_WIN32(GetLastError()));
                const DWORD size = SizeofResource(instance, resource);
                HGLOBAL loaded = LoadResource(instance, resource);
                auto bytes = static_cast<BYTE*>(LockResource(loaded));
                if (!size || !loaded || !bytes) throw std::runtime_error("Embedded PNG resource is empty");
                ComPtr<IWICStream> stream;
                ComPtr<IWICBitmapDecoder> decoder;
                ComPtr<IWICBitmapFrameDecode> decoded;
                ComPtr<IWICFormatConverter> converter;
                checked(factory->CreateStream(&stream), "Create PNG stream");
                checked(stream->InitializeFromMemory(bytes, size), "Initialize PNG stream");
                checked(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                           WICDecodeMetadataCacheOnLoad, &decoder), "Decode embedded PNG");
                checked(decoder->GetFrame(0, &decoded), "Read embedded PNG frame");
                UINT width = 0, height = 0;
                checked(decoded->GetSize(&width, &height), "Read PNG dimensions");
                if (width != frameWidth || height != frameHeight)
                    throw std::runtime_error("Embedded PNG must retain its original 60x120 size");
                checked(factory->CreateFormatConverter(&converter), "Create PNG converter");
                checked(converter->Initialize(decoded.Get(), GUID_WICPixelFormat32bppPBGRA,
                           WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom),
                        "Convert PNG to premultiplied BGRA");
                std::vector<std::uint8_t> pixels(width * height * 4);
                checked(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()),
                                               pixels.data()), "Copy PNG pixels");
                const unsigned x = (index % 6) * cellWidth + 1;
                const unsigned y = (index / 6) * cellHeight + 1;
                for (unsigned row = 0; row < height; ++row)
                    std::memcpy(atlasPixels.data() + ((y + row) * atlasWidth + x) * 4,
                                pixels.data() + row * width * 4, width * 4);
                frames[animation].push_back(D2D1::RectU(x, y, x + width, y + height));
            }
        }
        stats.decodedFrames = index;
    }

    void releaseTargets() noexcept {
        if (context) context->SetTarget(nullptr);
        for (auto& t : targets) {
            if (t.visual) t.visual->SetContent(nullptr);
            if (t.compositionTarget) t.compositionTarget->SetRoot(nullptr);
        }
        if (composition) composition->Commit();
        targets.clear();
        stats.targetCount = 0;
    }

    void releaseGpu() noexcept {
        releaseTargets();
        atlas.Reset();
        context.Reset();
        d2dDevice.Reset();
        d2dFactory.Reset();
        composition.Reset();
        dxgiFactory.Reset();
        if (immediate) immediate->ClearState();
        immediate.Reset();
        d3d.Reset();
    }

    void createTargets() {
        std::vector<TargetGpu> created;
        created.reserve(targetDescriptions.size());
        for (const auto& description : targetDescriptions) {
            TargetGpu t;
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = static_cast<UINT>(description.bounds.right - description.bounds.left);
            desc.Height = static_cast<UINT>(description.bounds.bottom - description.bounds.top);
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            checked(dxgiFactory->CreateSwapChainForComposition(d3d.Get(), &desc, nullptr,
                                                              &t.swapchain), "Create composition swapchain");
            checked(t.swapchain->GetBuffer(0, IID_PPV_ARGS(&t.backbuffer)), "Get composition backbuffer");
            ComPtr<IDXGISurface> surface;
            checked(t.backbuffer.As(&surface), "Get backbuffer surface");
            const auto properties = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                D2D1::PixelFormat(desc.Format, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
            checked(context->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &t.bitmap),
                    "Create D2D composition target");
            checked(context->CreateSpriteBatch(&t.batch), "Create sprite batch");
            if (options.enableReadback) {
                D3D11_TEXTURE2D_DESC captureDesc{};
                t.backbuffer->GetDesc(&captureDesc);
                captureDesc.Usage = D3D11_USAGE_STAGING;
                captureDesc.BindFlags = 0;
                captureDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                captureDesc.MiscFlags = 0;
                checked(d3d->CreateTexture2D(&captureDesc, nullptr, &t.capture), "Create diagnostic capture");
            }
            checked(composition->CreateTargetForHwnd(description.window, TRUE, &t.compositionTarget),
                    "Create DirectComposition HWND target");
            checked(composition->CreateVisual(&t.visual), "Create composition visual");
            checked(t.visual->SetContent(t.swapchain.Get()), "Set visual swapchain");
            checked(t.compositionTarget->SetRoot(t.visual.Get()), "Set composition root");
            created.push_back(std::move(t));
        }
        checked(composition->Commit(), "Commit composition targets");
        targets = std::move(created);
        stats.targetCount = static_cast<unsigned>(targets.size());
    }

    void createGpu() {
        checked(D3D11CreateDevice(nullptr, options.useWarp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE,
                                 nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &d3d, nullptr, &immediate), "Create D3D11 BGRA device");
        ComPtr<IDXGIDevice> dxgi;
        checked(d3d.As(&dxgi), "Get DXGI device");
        ComPtr<IDXGIAdapter> adapter;
        checked(dxgi->GetAdapter(&adapter), "Get DXGI adapter");
        checked(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)), "Get DXGI factory");
        D2D1_FACTORY_OPTIONS factoryOptions{};
        checked(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                 &factoryOptions, reinterpret_cast<void**>(d2dFactory.GetAddressOf())),
                "Create Direct2D factory");
        checked(d2dFactory->CreateDevice(dxgi.Get(), &d2dDevice), "Create Direct2D device");
        ComPtr<ID2D1DeviceContext> basicContext;
        checked(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &basicContext),
                "Create Direct2D context");
        checked(basicContext.As(&context), "Require Windows 10 ID2D1DeviceContext3 SpriteBatch support");
        context->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
        context->SetDpi(96, 96);
        context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        const auto bitmapProperties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        checked(context->CreateBitmap(D2D1::SizeU(atlasWidth, atlasHeight), atlasPixels.data(),
                                     atlasWidth * 4, &bitmapProperties, &atlas), "Upload shared sprite atlas");
        checked(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition)),
                "Create DirectComposition device");
        createTargets();
        ++stats.deviceGeneration;
        ++stats.atlasUploads;
        stats.warp = options.useWarp;
    }

    void draw(const std::vector<RenderSprite>& sprites) {
        for (std::size_t i = 0; i < targets.size(); ++i) {
            auto& target = targets[i];
            const RECT& bounds = targetDescriptions[i].bounds;
            destinations.clear();
            sources.clear();
            transforms.clear();
            bool reflected = false;
            for (const auto& sprite : sprites) {
                if (sprite.animation >= frames.size() || sprite.frame >= frames[sprite.animation].size())
                    throw std::invalid_argument("RenderSprite animation/frame is outside embedded animations");
                if (!std::isfinite(sprite.x) || !std::isfinite(sprite.y) ||
                    !std::isfinite(sprite.width) || !std::isfinite(sprite.height) ||
                    sprite.width <= 0 || sprite.height <= 0)
                    throw std::invalid_argument("RenderSprite requires finite coordinates and positive size");
                if (sprite.x >= bounds.right || sprite.y >= bounds.bottom ||
                    sprite.x + sprite.width <= bounds.left || sprite.y + sprite.height <= bounds.top)
                    continue;
                const float left = sprite.x - bounds.left, top = sprite.y - bounds.top;
                destinations.push_back(D2D1::RectF(left, top, left + sprite.width, top + sprite.height));
                sources.push_back(frames[sprite.animation][sprite.frame]);
                transforms.push_back(sprite.mirror
                    ? D2D1::Matrix3x2F(-1, 0, 0, 1, 2 * left + sprite.width, 0)
                    : D2D1::Matrix3x2F::Identity());
                reflected = reflected || sprite.mirror;
            }
            const UINT32 count = static_cast<UINT32>(destinations.size());
            const UINT32 existing = target.batch->GetSpriteCount();
            if (count > existing)
                checked(target.batch->AddSprites(count - existing, destinations.data() + existing,
                                                 sources.data() + existing), "Grow sprite batch");
            target.hasTransforms = target.hasTransforms || reflected;
            if (count)
                checked(target.batch->SetSprites(0, count, destinations.data(), sources.data(), nullptr,
                        target.hasTransforms ? transforms.data() : nullptr), "Update sprite batch");
            context->SetTarget(target.bitmap.Get());
            context->BeginDraw();
            context->Clear(D2D1::ColorF(0, 0, 0, 0));
            if (count)
                context->DrawSpriteBatch(target.batch.Get(), 0, count, atlas.Get(),
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, D2D1_SPRITE_OPTIONS_CLAMP_TO_SOURCE_RECTANGLE);
            checked(context->EndDraw(), "End sprite drawing");
            if (target.capture) {
                immediate->CopyResource(target.capture.Get(), target.backbuffer.Get());
                target.captured = true;
            }
            checked(target.swapchain->Present(0, 0), "Present composition frame");
            ++stats.presents;
            stats.submittedSprites += count;
            if (count) ++stats.drawCalls;
        }
        context->SetTarget(nullptr);
    }
};

SpriteRenderer::SpriteRenderer() : impl_(std::make_unique<Impl>()) {}
SpriteRenderer::~SpriteRenderer() = default;

void SpriteRenderer::initialize(HINSTANCE instance, const std::vector<RenderTarget>& targets,
                                RendererOptions options) {
    if (impl_->initialized) throw std::logic_error("SpriteRenderer is already initialized");
    validateTargets(targets);
    auto candidate = std::make_unique<Impl>();
    candidate->instance = instance;
    candidate->options = options;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(com)) candidate->comInitialized = true;
    else if (com != RPC_E_CHANGED_MODE) checked(com, "Initialize COM for renderer");
    candidate->decodeAtlas();
    candidate->targetDescriptions = targets;
    candidate->createGpu();
    candidate->initialized = true;
    impl_ = std::move(candidate);
}

void SpriteRenderer::setTargets(const std::vector<RenderTarget>& targets) {
    impl_->requireInitialized();
    validateTargets(targets);
    impl_->releaseTargets();
    impl_->targetDescriptions = targets;
    try { impl_->createTargets(); }
    catch (const GraphicsError& error) {
        impl_->releaseTargets();
        if (!deviceLost(error.result)) throw;
        impl_->stats.lastDeviceRemovalReason = impl_->d3d->GetDeviceRemovedReason();
        // createGpu rebuilds and retries the requested target descriptions once.
        // It must not restore the topology that was detached above.
        rebuildDevice();
    }
    catch (...) { impl_->releaseTargets(); throw; }
}

void SpriteRenderer::render(const std::vector<RenderSprite>& sprites, bool visible) {
    impl_->requireInitialized();
    if (!visible || impl_->targets.empty()) return;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        try { impl_->draw(sprites); return; }
        catch (const GraphicsError& error) {
            if (attempt || !deviceLost(error.result)) throw;
            impl_->stats.lastDeviceRemovalReason = impl_->d3d->GetDeviceRemovedReason();
            rebuildDevice();
        }
    }
}

void SpriteRenderer::rebuildDevice() {
    impl_->requireInitialized();
    impl_->releaseGpu();
    try { impl_->createGpu(); }
    catch (...) { impl_->releaseGpu(); throw; }
}

const std::array<AnimationMetadata, 3>& SpriteRenderer::animations() const {
    impl_->requireInitialized();
    return impl_->metadata;
}

RendererDiagnostics SpriteRenderer::diagnostics() const { return impl_->stats; }

RenderReadback SpriteRenderer::readback(unsigned targetIndex) const {
    impl_->requireInitialized();
    if (!impl_->options.enableReadback) throw std::logic_error("Renderer readback was not enabled");
    if (targetIndex >= impl_->targets.size()) throw std::out_of_range("Renderer readback target is absent");
    const auto& target = impl_->targets[targetIndex];
    if (!target.captured) throw std::logic_error("Renderer target has no submitted frame");
    D3D11_TEXTURE2D_DESC desc{};
    target.capture->GetDesc(&desc);
    RenderReadback result{desc.Width, desc.Height, std::vector<std::uint8_t>(desc.Width * desc.Height * 4)};
    D3D11_MAPPED_SUBRESOURCE mapped{};
    checked(impl_->immediate->Map(target.capture.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map diagnostic frame");
    for (unsigned row = 0; row < result.height; ++row)
        std::memcpy(result.bgra.data() + row * result.width * 4,
                    static_cast<const std::uint8_t*>(mapped.pData) + row * mapped.RowPitch, result.width * 4);
    impl_->immediate->Unmap(target.capture.Get(), 0);
    return result;
}
