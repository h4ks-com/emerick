#include "emerick/core/warp_map.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace emerick::core {

namespace {

// The two points around position, picked by key, or the outermost pair when position lies outside them.
std::size_t segmentIndex(std::span<const WarpPoint> points, double position, double WarpPoint::* key) {
    const auto after = std::ranges::upper_bound(points, position, {}, key);
    const auto index = static_cast<std::size_t>(after - points.begin());
    return std::clamp<std::size_t>(index, 1, points.size() - 1) - 1;
}

double mapPosition(std::span<const WarpPoint> points, double position, double WarpPoint::* from,
                   double WarpPoint::* to) {
    if (points.empty()) {
        return position;
    }
    if (points.size() == 1 || position <= points.front().*from) {
        return points.front().*to + (position - points.front().*from);
    }
    if (position >= points.back().*from) {
        return points.back().*to + (position - points.back().*from);
    }
    const std::size_t index = segmentIndex(points, position, from);
    const WarpPoint& left = points[index];
    const WarpPoint& right = points[index + 1];
    const double share = (position - left.*from) / (right.*from - left.*from);
    return left.*to + (share * (right.*to - left.*to));
}

}  // namespace

std::optional<std::string> warpError(std::span<const WarpPoint> points) {
    for (std::size_t index = 1; index < points.size(); ++index) {
        const WarpPoint& before = points[index - 1];
        const WarpPoint& point = points[index];
        if (point.source <= before.source || point.target <= before.target) {
            return "warp point " + std::to_string(index) +
                   " must lie after the point before it in both the source and the timeline";
        }
    }
    return std::nullopt;
}

std::vector<double> segmentRatios(std::span<const WarpPoint> points) {
    if (points.size() < 2) {
        return {};
    }
    return std::views::iota(std::size_t{1}, points.size()) | std::views::transform([&](std::size_t index) {
               const WarpPoint& left = points[index - 1];
               const WarpPoint& right = points[index];
               return (right.target - left.target) / (right.source - left.source);
           }) |
           std::ranges::to<std::vector>();
}

double sourceAt(std::span<const WarpPoint> points, double target) {
    return mapPosition(points, target, &WarpPoint::target, &WarpPoint::source);
}

double targetAt(std::span<const WarpPoint> points, double source) {
    return mapPosition(points, source, &WarpPoint::source, &WarpPoint::target);
}

}  // namespace emerick::core
