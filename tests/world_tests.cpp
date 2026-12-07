#include "fish_world.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(double actual, double expected, const char* message) {
    require(std::abs(actual - expected) < 0.000001, message);
}

void stalled_frames_discard_excess_catch_up() {
    fish::FishWorld world({{0, 0, 2000, 1200}});
    world.AddFish({fish::AnimationKind::Walk, fish::Point{200, 200},
                   fish::Point{200, 200}, {120, 60}});
    world.SetFlying(true);
    world.Update(3600);
    near(world.Fish().back().position.x, 320, "a stall advances at most one second");
    world.Update(-5);
    world.Update(std::nan(""));
    near(world.Fish().back().position.x, 320, "invalid deltas do not move fish");
}

void fish_reflect_at_negative_monitor_edges() {
    fish::FishWorld whole({{-1000, -400, 0, 400}});
    fish::FishWorld split({{-1000, -400, 0, 400}});
    const fish::FishSpawn spawn{fish::AnimationKind::Walk, fish::Point{-100, -350},
                                fish::Point{-100, -350}, {120, -100}};
    whole.AddFish(spawn);
    split.AddFish(spawn);
    whole.SetFlying(true);
    split.SetFlying(true);
    whole.Update(1);
    for (int i = 0; i < 10; ++i) split.Update(0.1);
    near(whole.Fish().back().position.x, -140, "right edge reflects overshoot");
    near(whole.Fish().back().position.y, -350, "negative top edge reflects overshoot");
    require(whole.Fish().back().velocity.x < 0, "horizontal direction reflects");
    near(split.Fish().back().position.x, -140, "reflections preserve elapsed speed");
}

void the_desktop_union_allows_seams_and_blocks_gaps() {
    fish::FishWorld adjacent({{-500, 0, 0, 500}, {0, 0, 500, 500}});
    adjacent.AddFish({fish::AnimationKind::Walk, fish::Point{-100, 100},
                      fish::Point{-100, 100}, {120, 0}});
    adjacent.SetFlying(true);
    adjacent.Update(1);
    near(adjacent.Fish().back().position.x, 20, "adjacent screens share a movement area");

    fish::FishWorld gap({{-500, 0, 0, 500}, {100, 0, 600, 500}});
    gap.AddFish({fish::AnimationKind::Walk, fish::Point{-100, 100},
                 fish::Point{-100, 100}, {120, 0}});
    gap.SetFlying(true);
    gap.Update(1);
    near(gap.Fish().back().position.x, -140, "fish reflect before invisible gaps");

    fish::FishWorld offset({{-500, 0, 0, 500}, {0, 200, 500, 700}});
    offset.AddFish({fish::AnimationKind::Walk, fish::Point{-100, 100},
                    fish::Point{-100, 100}, {120, 0}});
    offset.SetFlying(true);
    offset.Update(1);
    near(offset.Fish().back().position.x, -140, "partial seam cannot hide part of a sprite");
}

void animation_uses_time_and_preserves_ping_pong_mirroring() {
    auto animations = fish::DefaultAnimations();
    animations[0] = {3, 10, true, 60, 120};
    animations[1] = {4, 10, false, 60, 120};
    fish::FishWorld world({{0, 0, 1000, 1000}}, animations);
    world.AddFish({fish::AnimationKind::Walk, {}, {}, {0, 0}});
    world.Update(0.3);
    require(world.Fish().back().frame == 1, "ping-pong goes 0 1 2 1");
    world.Update(0.5);
    require(world.Fish().back().frame == 0, "two ping-pong cycles return to zero");
    require(world.Fish().back().facingLeft, "four endpoint turns mirror the sprite");
    world.AddFish({fish::AnimationKind::Idle, {}, {}, {0, 0}});
    world.Update(0.5);
    require(world.Fish().back().frame == 1, "idle animation loops normally");
    require(!world.Fish().back().facingLeft, "looping idle does not mirror");
}

void animation_pause_does_not_pause_flight_and_activity_restores_home() {
    fish::FishWorld world({{0, 0, 2000, 1200}});
    world.AddFish({fish::AnimationKind::Walk, fish::Point{200, 200},
                   fish::Point{200, 200}, {120, 0}});
    world.Update(0.1);
    const auto frame = world.Fish().back().frame;
    world.SetAnimationPaused(true);
    world.SetInactivity(119.99);
    world.Update(0.1);
    near(world.Fish().back().position.x, 200, "home stays put before two minutes");
    world.SetInactivity(120);
    world.Update(0.5);
    near(world.Fish().back().position.x, 260, "inactivity allows flight at two minutes");
    require(world.Fish().back().frame == frame, "animation remains paused during flight");
    world.SetInactivity(0);
    near(world.Fish().back().position.x, 200, "input returns home immediately");
    world.SetFlying(true);
    world.Update(0.5);
    world.SetInactivity(0);
    near(world.Fish().back().position.x, 260, "input preserves user-selected flight");
    world.SetFlying(false);
    near(world.Fish().back().position.x, 200, "home command returns to base");
    world.SetAnimationPaused(false);
    world.Update(0.1);
    require(world.Fish().back().frame != frame, "animation resumes from its paused phase");
}

void display_changes_recover_bases_and_leave_one_keeps_a_stable_id() {
    fish::FishWorld world({{-800, 0, 0, 600}, {100, 0, 900, 600}});
    require(world.Fish().size() == 1, "startup has exactly one fish");
    require(world.Fish().front().animation == fish::AnimationKind::NewYear,
            "startup preserves the holiday animation");
    const auto first = world.Fish().front().id;
    const auto removed = world.AddFish({fish::AnimationKind::Idle, fish::Point{700, 400},
                                        fish::Point{700, 400}, {0, 0}});
    world.SetMonitors({{-800, -200, 0, 400}});
    near(world.Fish().back().position.x, -60, "unplugged-screen fish moves to visible screen");
    near(world.Fish().back().position.y, 280, "fish height is included in recovery");
    near(world.Fish().back().base.x, -60, "base is recovered with the fish");
    world.SetHidden(true);
    world.LeaveOne();
    require(world.Hidden(), "visibility survives removal");
    require(world.Fish().size() == 1 && world.Fish().front().id == first,
            "leave-one retains the oldest fish");
    const auto added = world.AddFish();
    require(added > removed && added != first, "fish IDs are never reused");
    world.SetHidden(false);
    require(!world.Hidden(), "show restores visibility");
}

void placement_selects_topmost_and_drags_only_that_fish() {
    fish::FishWorld world({{-500, -200, 500, 500}});
    const auto lower = world.AddFish({fish::AnimationKind::Walk, fish::Point{-100, 0},
                                      fish::Point{-100, 0}, {0, 0}});
    const auto top = world.AddFish({fish::AnimationKind::Idle, fish::Point{-100, 0},
                                    fish::Point{-100, 0}, {120, 0}});
    world.SetFlying(true);
    world.BeginPlacement();
    require(world.HitTest({-90, 20}) == top, "last drawn fish wins selection");
    require(world.BeginDrag({-90, 20}), "placement starts on a fish");
    require(world.SelectedFish() == top, "selection uses stable ID");
    world.DragTo({110, 120});
    world.Update(0.5);
    near(world.Fish().back().position.x, 100, "drag retains pointer offset and suspends selected flight");
    near(world.Fish().back().position.y, 100, "drag uses desktop coordinates");
    require(world.Fish()[1].id == lower, "unselected fish is preserved");
    near(world.Fish()[1].base.x, -100, "drag does not modify another base");
    world.EndPlacement();
    require(!world.PlacementMode() && !world.SelectedFish(), "release clears placement and selection");
    world.SetFlying(false);
    near(world.Fish().back().position.x, 100, "released location becomes the new base");
    world.BeginPlacement();
    require(world.BeginDrag({110, 120}), "fish can be placed again");
    world.DragTo({1000, 1000});
    near(world.Fish().back().position.x, 440, "drag is clamped to available pixels");
    near(world.Fish().back().position.y, 380, "drag includes sprite height");
    world.EndPlacement(false);
    near(world.Fish().back().position.x, 100, "cancel restores original position");
    near(world.Fish().back().base.y, 100, "cancel restores original base");
}

void diagonal_travel_crosses_a_seam_when_the_sprite_reaches_it() {
    fish::FishWorld whole({{0, 0, 500, 500}, {500, 200, 1000, 700}});
    fish::FishWorld split({{0, 0, 500, 500}, {500, 200, 1000, 700}});
    const fish::FishSpawn spawn{fish::AnimationKind::Walk, fish::Point{400, 180},
                                fish::Point{400, 180}, {100, 100}};
    whole.AddFish(spawn);
    split.AddFish(spawn);
    whole.SetFlying(true);
    split.SetFlying(true);
    whole.Update(1);
    for (int i = 0; i < 10; ++i) split.Update(0.1);
    near(whole.Fish().back().position.x, 500, "diagonal flight reaches the shared area before the seam");
    near(whole.Fish().back().position.y, 280, "diagonal travel preserves vertical speed");
    near(split.Fish().back().position.x, 500, "topology crossings do not depend on frame count");
}

void a_sprite_that_fills_one_axis_can_still_move_on_the_other() {
    auto animations = fish::DefaultAnimations();
    animations[0] = {1, 10, true, 100, 50};
    fish::FishWorld world({{0, 0, 100, 500}}, animations);
    world.AddFish({fish::AnimationKind::Walk, fish::Point{0, 100},
                   fish::Point{0, 100}, {120, 100}});
    world.SetFlying(true);
    world.Update(1);
    near(world.Fish().back().position.x, 0, "sprite width fills the narrow monitor");
    near(world.Fish().back().position.y, 200, "constrained horizontal travel does not block vertical motion");
    require(world.Fish().back().frame == 0, "one-frame animations stay valid");
}

void malformed_spawn_data_is_rejected_without_changing_the_world() {
    fish::FishWorld world({{0, 0, 1000, 1000}});
    bool rejected = false;
    try {
        world.AddFish({fish::AnimationKind::Walk, {}, {}, {std::nan(""), 100}});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "non-finite velocity is rejected at the public seam");
    require(world.Fish().size() == 1, "rejected spawn does not create a fish");
}

void animation_phase_does_not_overflow_for_large_valid_rates() {
    auto animations = fish::DefaultAnimations();
    animations[0] = {3, 1e308, true, 60, 120};
    fish::FishWorld world({{0, 0, 1000, 1000}}, animations);
    world.AddFish({fish::AnimationKind::Walk, {}, {}, {0, 0}});
    world.Update(1);
    world.Update(1);
    require(world.Fish().back().frame == 0, "whole large-rate periods return to frame zero");
    require(!world.Fish().back().facingLeft, "whole large-rate mirror periods preserve direction");
    require(std::isfinite(world.Fish().back().animationTime), "animation phase stays finite");
}

void the_default_idle_animation_uses_all_twelve_resource_frames() {
    fish::FishWorld world({{0, 0, 1000, 1000}});
    world.AddFish({fish::AnimationKind::Idle, {}, {}, {0, 0}});
    world.Update(1);
    require(world.Fish().back().frame == 10, "default idle includes frame ten");
    world.Update(0.1);
    require(world.Fish().back().frame == 11, "default idle includes frame eleven");
    world.Update(0.1);
    require(world.Fish().back().frame == 0, "default idle wraps after all twelve frames");
}

void speed_uses_elapsed_seconds() {
    fish::FishWorld whole({{0, 0, 2000, 1200}});
    fish::FishWorld split({{0, 0, 2000, 1200}});
    const fish::FishSpawn spawn{fish::AnimationKind::Walk, fish::Point{200, 200},
                                fish::Point{200, 200}, {120, 60}};
    whole.AddFish(spawn);
    split.AddFish(spawn);
    whole.SetFlying(true);
    split.SetFlying(true);
    whole.Update(1.0);
    for (int i = 0; i < 100; ++i) split.Update(0.01);
    near(whole.Fish().back().position.x, 320, "one second moves 120 pixels");
    near(whole.Fish().back().position.y, 260, "one second moves 60 pixels");
    near(split.Fish().back().position.x, 320, "100 calls preserve speed");
    near(split.Fish().back().position.y, 260, "100 calls preserve vertical speed");
}
}

int main() {
    try {
        speed_uses_elapsed_seconds();
        stalled_frames_discard_excess_catch_up();
        fish_reflect_at_negative_monitor_edges();
        the_desktop_union_allows_seams_and_blocks_gaps();
        animation_uses_time_and_preserves_ping_pong_mirroring();
        animation_pause_does_not_pause_flight_and_activity_restores_home();
        display_changes_recover_bases_and_leave_one_keeps_a_stable_id();
        placement_selects_topmost_and_drags_only_that_fish();
        diagonal_travel_crosses_a_seam_when_the_sprite_reaches_it();
        a_sprite_that_fills_one_axis_can_still_move_on_the_other();
        malformed_spawn_data_is_rejected_without_changing_the_world();
        animation_phase_does_not_overflow_for_large_valid_rates();
        the_default_idle_animation_uses_all_twelve_resource_frames();
        std::cout << "world_tests: 13 passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "world_tests: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
