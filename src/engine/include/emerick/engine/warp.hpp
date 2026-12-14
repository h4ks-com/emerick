#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace emerick::engine {

// How a warped clip fills the time between its warp points. Poly and mono stretch with the pitch kept, mono tuned for
// one voice; slice cuts the audio at each point and moves the pieces unstretched; speed resamples, so the pitch
// follows the speed.
enum class StretchMode : std::uint8_t { poly, mono, slice, speed };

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

using Channels = std::vector<std::vector<float>>;

// Renders frames of output in which each point's source frame plays at its target frame, reading silence outside the
// input. A render that sees cancel set returns early with what it has.
Channels renderWarped(const Channels& input, std::span<const WarpPoint> points, std::size_t frames, StretchMode mode,
                      double sampleRate, const std::atomic<bool>& cancel);

}  // namespace emerick::engine
