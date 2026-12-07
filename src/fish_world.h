#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace fish {
struct Point { double x = 0; double y = 0; };
// Monitor rectangles use the physical desktop edges (right/bottom exclusive).
struct WorldRect { double left; double top; double right; double bottom; };
enum class AnimationKind { Walk, Idle, NewYear };
struct AnimationDefinition {
    std::uint32_t frameCount = 1;
    double fps = 10;
    bool pingPong = true;
    double width = 60;
    double height = 120;
};
// Ordered as Walk, Idle, NewYear. The idle set loops; the other two ping-pong.
using AnimationDefinitions = std::array<AnimationDefinition, 3>;
AnimationDefinitions DefaultAnimations();
using FishId = std::uint64_t;
struct FishSpawn {
    AnimationKind animation = AnimationKind::Walk;
    std::optional<Point> position;
    std::optional<Point> base;
    Point velocity{187.5, 187.5};
};
struct FishState {
    FishId id;
    Point position;
    Point velocity;
    Point base;
    AnimationKind animation;
    double animationTime = 0; // Seconds within the repeating animation/mirror phase.
    std::uint32_t frame = 0;
    bool facingLeft = false;
};

// A portable world in physical desktop pixels. Velocities are pixels/second.
// Construction starts one NewYear fish at the first monitor's bottom-right base.
// Invalid animation definitions or non-finite spawn values throw invalid_argument.
class FishWorld {
public:
    explicit FishWorld(std::vector<WorldRect> monitors = {},
                       AnimationDefinitions animations = DefaultAnimations());
    // Draw order is container order. IDs survive add/removal; element references do not.
    const std::vector<FishState>& Fish() const noexcept { return fish_; }
    FishId AddFish(const FishSpawn& spawn = {});
    void LeaveOne();
    // Invalid rectangles are ignored. Empty topology freezes motion. Bases and
    // positions are projected onto the visible union when displays return/change.
    void SetMonitors(std::vector<WorldRect> monitors);
    void SetHidden(bool hidden);
    bool Hidden() const noexcept { return hidden_; }
    void SetFlying(bool flying);
    // The controller supplies OS idle time; Update does not invent user input.
    void SetInactivity(double idleSeconds);
    void SetAnimationPaused(bool paused) noexcept { animationPaused_ = paused; }
    bool Flying() const noexcept { return flying_ || inactive_; }
    bool AnimationPaused() const noexcept { return animationPaused_; }
    // Delta is finite seconds; a stall advances at most 1 second and excess is
    // discarded; motion handles at most 32 collisions, discarding any remainder.
    // Animation pause leaves motion running. Hidden worlds can tick.
    void Update(double seconds);

    // Hit testing follows reverse drawing order. Dragging changes one base,
    // keeps the grab offset, and never moves monitor windows. End also exits
    // placement; commit=false restores the original position and base.
    std::optional<FishId> HitTest(Point point) const;
    void BeginPlacement();
    bool BeginDrag(Point point);
    void DragTo(Point point);
    void EndPlacement(bool commit = true);
    bool PlacementMode() const noexcept { return placement_; }
    std::optional<FishId> SelectedFish() const noexcept { return selected_; }

private:
    std::vector<WorldRect> monitors_;
    std::vector<FishState> fish_;
    AnimationDefinitions animations_;
    std::array<std::vector<WorldRect>, 3> allowed_;
    FishId nextId_ = 1;
    bool flying_ = false;
    bool inactive_ = false;
    bool animationPaused_ = false;
    bool hidden_ = false;
    bool placement_ = false;
    std::optional<FishId> selected_;
    Point grabOffset_;
    Point originalPosition_;
    Point originalBase_;
};
} // namespace fish
