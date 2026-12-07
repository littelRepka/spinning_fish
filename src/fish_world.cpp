#include "fish_world.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace fish {
namespace {
using Interval = std::pair<double, double>;

std::vector<Interval> mergeIntervals(std::vector<Interval> intervals) {
    std::sort(intervals.begin(), intervals.end());
    std::vector<Interval> merged;
    for (const auto& interval : intervals) {
        if (merged.empty() || interval.first > merged.back().second) merged.push_back(interval);
        else merged.back().second = std::max(merged.back().second, interval.second);
    }
    return merged;
}

std::vector<Interval> intersect(const std::vector<Interval>& a, const std::vector<Interval>& b) {
    std::vector<Interval> result;
    for (const auto& left : a) for (const auto& right : b) {
        const double low = std::max(left.first, right.first);
        const double high = std::min(left.second, right.second);
        if (low <= high) result.emplace_back(low, high);
    }
    return result;
}

// Erode the actual monitor union by the sprite rectangle. Precomputing its
// horizontal bands keeps ordinary updates independent of monitor gaps/overlaps.
std::vector<WorldRect> allowedRegions(const std::vector<WorldRect>& monitors,
                                      double width, double height) {
    std::vector<double> cuts;
    for (const auto& monitor : monitors) {
        cuts.insert(cuts.end(), {monitor.top - height, monitor.top,
                                monitor.bottom - height, monitor.bottom});
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::vector<WorldRect> result;
    const auto addBand = [&](double low, double high) {
        const double y = low + (high - low) / 2;
        std::vector<double> rows{y, y + height};
        for (const auto& monitor : monitors) {
            if (monitor.top > y && monitor.top < y + height) rows.push_back(monitor.top);
            if (monitor.bottom > y && monitor.bottom < y + height) rows.push_back(monitor.bottom);
        }
        std::sort(rows.begin(), rows.end());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        std::vector<Interval> covered;
        for (std::size_t row = 1; row < rows.size(); ++row) {
            const double mid = rows[row - 1] + (rows[row] - rows[row - 1]) / 2;
            std::vector<Interval> intervals;
            for (const auto& monitor : monitors) {
                if (monitor.top <= mid && monitor.bottom >= mid)
                    intervals.emplace_back(monitor.left, monitor.right);
            }
            intervals = mergeIntervals(std::move(intervals));
            covered = row == 1 ? intervals : intersect(covered, intervals);
            if (covered.empty()) return;
        }
        for (const auto& interval : covered) {
            if (interval.second - interval.first >= width)
                result.push_back({interval.first, low, interval.second - width, high});
        }
    };
    for (std::size_t index = 0; index < cuts.size(); ++index) {
        addBand(cuts[index], cuts[index]);
        if (index + 1 < cuts.size()) addBand(cuts[index], cuts[index + 1]);
    }
    // A monitor smaller than a sprite cannot contain it: retain a visible anchor
    // rather than sending its top-left to an unavailable desktop location.
    if (result.empty()) for (const auto& monitor : monitors)
        result.push_back({monitor.left, monitor.top, monitor.left, monitor.top});
    return result;
}

Point clamp(Point point, const WorldRect& rect) {
    return {std::clamp(point.x, rect.left, rect.right),
            std::clamp(point.y, rect.top, rect.bottom)};
}

Point project(Point point, const std::vector<WorldRect>& regions) {
    Point result = point;
    double nearest = std::numeric_limits<double>::infinity();
    for (const auto& region : regions) {
        const Point projected = clamp(point, region);
        if (projected.x == point.x && projected.y == point.y) return point;
        const double distance = std::hypot(point.x - projected.x, point.y - projected.y);
        if (distance < nearest) { nearest = distance; result = projected; }
    }
    return result;
}

// A ray intersects each allowed rectangle for one interval of time. Joining
// those intervals finds the exact next desktop edge, including offset seams.
double rayReach(Point point, Point velocity, const std::vector<WorldRect>& regions,
                double seconds) {
    constexpr double tolerance = 1e-10;
    double reached = 0;
    for (std::size_t pass = 0; pass <= regions.size(); ++pass) {
        const double previous = reached;
        for (const auto& region : regions) {
            double entry = -std::numeric_limits<double>::infinity();
            double exit = std::numeric_limits<double>::infinity();
            const auto clip = [&](double position, double speed, double low, double high) {
                if (speed == 0) return position >= low - tolerance && position <= high + tolerance;
                const double a = (low - position) / speed;
                const double b = (high - position) / speed;
                entry = std::max(entry, std::min(a, b));
                exit = std::min(exit, std::max(a, b));
                return entry <= exit + tolerance;
            };
            if (clip(point.x, velocity.x, region.left, region.right) &&
                clip(point.y, velocity.y, region.top, region.bottom) &&
                entry <= reached + tolerance && exit > reached)
                reached = std::min(seconds, exit);
            if (reached >= seconds) return seconds;
        }
        if (reached == previous) break;
    }
    return reached;
}

bool move(FishState& fish, const std::vector<WorldRect>& regions, double seconds) {
    if (regions.empty()) return false;
    bool horizontalBounce = false;
    bool constrainedX = false;
    bool constrainedY = false;
    // Ordinary desktop movement has few collisions. Pathological velocities or
    // tiny screens cannot turn one delayed frame into an unbounded catch-up.
    for (int collision = 0; collision < 32 && seconds > 1e-10; ++collision) {
        const Point velocity{constrainedX ? 0 : fish.velocity.x, constrainedY ? 0 : fish.velocity.y};
        const double elapsed = rayReach(fish.position, velocity, regions, seconds);
        fish.position.x += velocity.x * elapsed;
        fish.position.y += velocity.y * elapsed;
        seconds -= elapsed;
        if (seconds <= 1e-10) break;
        const bool xBlocked = velocity.x != 0 &&
            rayReach(fish.position, {velocity.x, 0}, regions, seconds) <= 1e-10;
        const bool yBlocked = velocity.y != 0 &&
            rayReach(fish.position, {0, velocity.y}, regions, seconds) <= 1e-10;
        const bool stuckX = xBlocked &&
            rayReach(fish.position, {-velocity.x, 0}, regions, seconds) <= 1e-10;
        const bool stuckY = yBlocked &&
            rayReach(fish.position, {0, -velocity.y}, regions, seconds) <= 1e-10;
        if (stuckX || stuckY) {
            constrainedX = constrainedX || stuckX;
            constrainedY = constrainedY || stuckY;
            continue;
        }
        // At a concave corner either axial path can be valid while the diagonal
        // is not. Reflect both axes there so the fish remains on the desktop.
        if (xBlocked || (!xBlocked && !yBlocked)) {
            fish.velocity.x = -fish.velocity.x;
            horizontalBounce = horizontalBounce || fish.velocity.x != 0;
        }
        if (yBlocked || (!xBlocked && !yBlocked)) fish.velocity.y = -fish.velocity.y;
    }
    fish.position = project(fish.position, regions);
    return horizontalBounce;
}
} // namespace

AnimationDefinitions DefaultAnimations() {
    return {{{6, 10, true, 60, 120}, {10, 10, false, 60, 120}, {6, 10, true, 60, 120}}};
}

FishWorld::FishWorld(std::vector<WorldRect> monitors, AnimationDefinitions animations)
    : monitors_(std::move(monitors)), animations_(animations) {
    for (std::size_t index = 0; index < animations_.size(); ++index) {
        const auto& animation = animations_[index];
        if (animation.frameCount == 0 || !std::isfinite(animation.fps) || animation.fps < 0 ||
            !std::isfinite(animation.width) || animation.width <= 0 ||
            !std::isfinite(animation.height) || animation.height <= 0)
            throw std::invalid_argument("invalid animation definition");
    }
    SetMonitors(std::move(monitors_));
    AddFish({AnimationKind::NewYear, {}, {}, {187.5, 187.5}});
}

FishId FishWorld::AddFish(const FishSpawn& spawn) {
    const auto finite = [](Point point) { return std::isfinite(point.x) && std::isfinite(point.y); };
    if (!finite(spawn.velocity) || (spawn.position && !finite(*spawn.position)) ||
        (spawn.base && !finite(*spawn.base)))
        throw std::invalid_argument("fish coordinates and velocity must be finite");
    Point defaultBase{};
    if (!monitors_.empty()) defaultBase = {monitors_.front().right - 100, monitors_.front().bottom - 135};
    const auto index = static_cast<std::size_t>(spawn.animation);
    if (index >= animations_.size()) throw std::invalid_argument("invalid animation kind");
    const auto& regions = allowed_[index];
    const Point base = project(spawn.base.value_or(defaultBase), regions);
    const Point position = project(spawn.position.value_or(base), regions);
    const FishId id = nextId_++;
    fish_.push_back({id, position, spawn.velocity, base, spawn.animation, 0, 0, spawn.velocity.x < 0});
    return id;
}

void FishWorld::LeaveOne() {
    EndPlacement(false);
    if (fish_.size() > 1) fish_.erase(fish_.begin() + 1, fish_.end());
}

void FishWorld::SetMonitors(std::vector<WorldRect> monitors) {
    EndPlacement(false);
    monitors.erase(std::remove_if(monitors.begin(), monitors.end(), [](const WorldRect& rect) {
        return !std::isfinite(rect.left) || !std::isfinite(rect.top) ||
               !std::isfinite(rect.right) || !std::isfinite(rect.bottom) ||
               rect.right <= rect.left || rect.bottom <= rect.top;
    }), monitors.end());
    monitors_ = std::move(monitors);
    for (std::size_t index = 0; index < animations_.size(); ++index)
        allowed_[index] = allowedRegions(monitors_, animations_[index].width, animations_[index].height);
    for (auto& fish : fish_) {
        const auto& regions = allowed_[static_cast<std::size_t>(fish.animation)];
        fish.base = project(fish.base, regions);
        fish.position = project(fish.position, regions);
    }
}

void FishWorld::SetFlying(bool flying) {
    if (flying_ == flying) return;
    flying_ = flying;
    for (auto& fish : fish_) fish.position = fish.base;
}

void FishWorld::SetInactivity(double idleSeconds) {
    if (!std::isfinite(idleSeconds) || idleSeconds < 0) return;
    const bool wasFlying = Flying();
    inactive_ = idleSeconds >= 120;
    if (wasFlying && !Flying()) for (auto& fish : fish_) fish.position = fish.base;
}

void FishWorld::SetHidden(bool hidden) {
    if (hidden) EndPlacement(false);
    hidden_ = hidden;
}

std::optional<FishId> FishWorld::HitTest(Point point) const {
    if (hidden_) return {};
    for (auto fish = fish_.rbegin(); fish != fish_.rend(); ++fish) {
        const auto& animation = animations_[static_cast<std::size_t>(fish->animation)];
        if (point.x >= fish->position.x && point.x < fish->position.x + animation.width &&
            point.y >= fish->position.y && point.y < fish->position.y + animation.height)
            return fish->id;
    }
    return {};
}

void FishWorld::BeginPlacement() {
    EndPlacement(false);
    placement_ = !hidden_;
}

bool FishWorld::BeginDrag(Point point) {
    if (!placement_ || selected_) return false;
    selected_ = HitTest(point);
    if (!selected_) return false;
    for (const auto& fish : fish_) if (fish.id == *selected_) {
        originalPosition_ = fish.position;
        originalBase_ = fish.base;
        grabOffset_ = {point.x - fish.position.x, point.y - fish.position.y};
        break;
    }
    return true;
}

void FishWorld::DragTo(Point point) {
    if (!selected_ || !std::isfinite(point.x) || !std::isfinite(point.y)) return;
    for (auto& fish : fish_) if (fish.id == *selected_) {
        fish.position = project({point.x - grabOffset_.x, point.y - grabOffset_.y},
                                allowed_[static_cast<std::size_t>(fish.animation)]);
        fish.base = fish.position;
        return;
    }
}

void FishWorld::EndPlacement(bool commit) {
    if (!commit && selected_) for (auto& fish : fish_) if (fish.id == *selected_) {
        fish.position = originalPosition_;
        fish.base = originalBase_;
        break;
    }
    selected_.reset();
    placement_ = false;
}

void FishWorld::Update(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0) return;
    seconds = std::min(seconds, 1.0);
    for (auto& fish : fish_) {
        const auto index = static_cast<std::size_t>(fish.animation);
        const auto& animation = animations_[index];
        if (!animationPaused_ && animation.fps > 0 && animation.frameCount > 1) {
            const double last = animation.frameCount - 1;
            const double framePeriod = animation.pingPong ? 2 * last : animation.frameCount;
            const double fullPeriod = animation.pingPong ? 8 * last : framePeriod;
            const double oldTicks = fish.animationTime * animation.fps;
            const double ticks = std::fmod(oldTicks + std::fmod(seconds * animation.fps, fullPeriod), fullPeriod);
            fish.animationTime = ticks / animation.fps;
            const double phase = std::fmod(std::floor(ticks + 1e-9), framePeriod);
            fish.frame = static_cast<std::uint32_t>(animation.pingPong && phase > last
                                                  ? 2 * last - phase : phase);
            if (animation.pingPong) {
                const double previousEpoch = std::fmod(std::floor((oldTicks + 1e-9) / (4 * last)), 2);
                const double currentEpoch = std::fmod(std::floor((ticks + 1e-9) / (4 * last)), 2);
                if (currentEpoch != previousEpoch) fish.facingLeft = !fish.facingLeft;
            }
        }
        if (selected_ && fish.id == *selected_) continue;
        if (Flying()) {
            if (move(fish, allowed_[index], seconds)) fish.facingLeft = fish.velocity.x < 0;
        } else {
            fish.position = fish.base;
        }
    }
}
} // namespace fish
