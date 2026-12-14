#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace emerick::core {

// The source frame that plays at the target frame of the output, both counted at the source's sample rate.
struct WarpPoint {
    double source = 0.0;
    double target = 0.0;

    bool operator==(const WarpPoint&) const = default;
};

// Why the points cannot warp, or nullopt when each point lies after the one before in both source and target.
std::optional<std::string> warpError(std::span<const WarpPoint> points);
// The output length over the source length of each stretch between neighbouring points.
std::vector<double> segmentRatios(std::span<const WarpPoint> points);
// The source position that plays at target. Before the first point and after the last the audio plays at its own
// speed, so no points play the source as it is.
double sourceAt(std::span<const WarpPoint> points, double target);
double targetAt(std::span<const WarpPoint> points, double source);

}  // namespace emerick::core
