#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// Positions, sizes and target bounds are physical desktop pixels, including
// negative monitor origins. Animation indices are walk=0, idle=1, newyear=2.
struct RenderSprite {
    float x = 0, y = 0, width = 60, height = 120;
    unsigned animation = 0, frame = 0;
    bool mirror = false;
};

struct RenderTarget {
    HWND window = nullptr; // Borrowed; the caller owns the window and its styles.
    RECT bounds{};
    float dpi = 96; // Describes the monitor; sprite dimensions remain pixels.
};

struct AnimationMetadata {
    unsigned frameCount = 0, width = 0, height = 0;
};

struct RendererOptions {
    bool useWarp = false; // Explicit software adapter for correctness checks.
    bool enableReadback = false; // Diagnostic capture; allocates once per target.
};

struct RendererDiagnostics {
    unsigned targetCount = 0, decodedFrames = 0;
    std::uint64_t presents = 0, submittedSprites = 0, drawCalls = 0;
    std::uint64_t deviceGeneration = 0, atlasUploads = 0;
    HRESULT lastDeviceRemovalReason = S_OK;
    bool warp = false;
};

struct RenderReadback {
    unsigned width = 0, height = 0;
    std::vector<std::uint8_t> bgra; // Tightly packed, premultiplied BGRA8.
};

// Owns all graphics resources, never HWNDs. Single-thread-affine: call all
// methods and destroy on the initialization thread. Failures throw std::exception
// with operation + HRESULT. Runtime device loss is rebuilt once and retried;
// an unsuccessful retry is reported to the controller for orderly shutdown.
class SpriteRenderer {
public:
    SpriteRenderer();
    ~SpriteRenderer();
    SpriteRenderer(const SpriteRenderer&) = delete;
    SpriteRenderer& operator=(const SpriteRenderer&) = delete;

    void initialize(HINSTANCE instance, const std::vector<RenderTarget>& targets,
                    RendererOptions options = {});
    // Replaces all targets, including their backbuffers. Detach old targets
    // before destroying their HWNDs. An empty list releases all targets.
    // Invalid input preserves the old targets. Recognized device loss rebuilds
    // the device and retries the requested topology once. Other graphics
    // failures (or a failed retry) throw with no targets attached, for orderly
    // controller shutdown.
    void setTargets(const std::vector<RenderTarget>& targets);
    void render(const std::vector<RenderSprite>& sprites, bool visible = true);
    void rebuildDevice();
    const std::array<AnimationMetadata, 3>& animations() const;
    RendererDiagnostics diagnostics() const;
    // Last submitted frame, captured before Present. Requires enableReadback;
    // it synchronizes GPU/CPU and is intentionally outside the normal frame path.
    RenderReadback readback(unsigned targetIndex) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
