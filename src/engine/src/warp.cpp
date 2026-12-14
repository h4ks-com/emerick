#include "emerick/engine/warp.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "warp_stretch.hpp"

namespace emerick::engine {

namespace {

using core::WarpPoint;

constexpr double kSliceFadeSeconds = 0.003;

float sampleAt(const std::vector<float>& channel, std::int64_t frame) {
    return frame < 0 || std::cmp_greater_equal(frame, channel.size()) ? 0.0F : channel[static_cast<std::size_t>(frame)];
}

// Catmull-Rom interpolation between the samples around position.
float interpolate(const std::vector<float>& channel, double position) {
    const double floor = std::floor(position);
    const auto at = static_cast<std::int64_t>(floor);
    const auto t = static_cast<float>(position - floor);
    const float p0 = sampleAt(channel, at - 1);
    const float p1 = sampleAt(channel, at);
    const float p2 = sampleAt(channel, at + 1);
    const float p3 = sampleAt(channel, at + 2);
    return p1 +
           (0.5F * t *
            (p2 - p0 + (t * ((2.0F * p0) - (5.0F * p1) + (4.0F * p2) - p3 + (t * ((3.0F * (p1 - p2)) + p3 - p0))))));
}

Channels renderSpeed(const Channels& input, std::span<const WarpPoint> points, std::size_t frames,
                     const std::atomic<bool>& cancel) {
    Channels output(input.size(), std::vector<float>(frames, 0.0F));
    for (std::size_t frame = 0; frame < frames && !cancel; ++frame) {
        const double source = core::sourceAt(points, static_cast<double>(frame));
        for (std::size_t channel = 0; channel < input.size(); ++channel) {
            output[channel][frame] = interpolate(input[channel], source);
        }
    }
    return output;
}

// Each piece starts at its point untouched, so its attack keeps every sample, plays until the next piece starts or
// its source reaches the next point, and fades out over its last few milliseconds. The piece before the first point
// ends at that point.
Channels renderSlices(const Channels& input, std::span<const WarpPoint> points, std::size_t frames, double sampleRate,
                      const std::atomic<bool>& cancel) {
    Channels output(input.size(), std::vector<float>(frames, 0.0F));
    const auto fade = static_cast<std::int64_t>(std::round(kSliceFadeSeconds * sampleRate));
    const auto total = static_cast<std::int64_t>(frames);
    const std::size_t pieces = points.size() + 1;
    for (std::size_t piece = 0; piece < pieces && !cancel; ++piece) {
        const WarpPoint anchor = points.empty() ? WarpPoint{} : points[piece == 0 ? 0 : piece - 1];
        const auto start = piece == 0 ? std::int64_t{0} : static_cast<std::int64_t>(std::round(anchor.target));
        std::int64_t end = piece + 1 < pieces ? static_cast<std::int64_t>(std::round(points[piece].target)) : total;
        if (piece > 0 && piece + 1 < pieces) {
            end = std::min(end, start + static_cast<std::int64_t>(std::round(points[piece].source - anchor.source)));
        }
        const auto offset = static_cast<std::int64_t>(std::round(anchor.source - anchor.target));
        const bool fadesOut = piece + 1 < pieces;
        for (std::int64_t frame = std::max<std::int64_t>(start, 0); frame < std::min(end, total); ++frame) {
            const float gain =
                fadesOut && end - frame <= fade ? static_cast<float>(end - frame - 1) / static_cast<float>(fade) : 1.0F;
            for (std::size_t channel = 0; channel < input.size(); ++channel) {
                output[channel][static_cast<std::size_t>(frame)] = gain * sampleAt(input[channel], frame + offset);
            }
        }
    }
    return output;
}

}  // namespace

Channels renderWarped(const Channels& input, std::span<const WarpPoint> points, std::size_t frames, StretchMode mode,
                      double sampleRate, const std::atomic<bool>& cancel) {
    switch (mode) {
        case StretchMode::slice:
            return renderSlices(input, points, frames, sampleRate, cancel);
        case StretchMode::speed:
            return renderSpeed(input, points, frames, cancel);
        case StretchMode::poly:
        case StretchMode::mono:
            return stretchWarped(input, points, frames, mode == StretchMode::mono, sampleRate, cancel);
    }
    return {};
}

}  // namespace emerick::engine
