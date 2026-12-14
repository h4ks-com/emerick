#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "emerick/core/warp_map.hpp"

namespace emerick::engine {

// How a warped clip fills the time between its warp points. Poly and mono stretch with the pitch kept, mono tuned for
// one voice; slice cuts the audio at each point and moves the pieces unstretched; speed resamples, so the pitch
// follows the speed.
enum class StretchMode : std::uint8_t { poly, mono, slice, speed };

// The ids of the stretch modes, in the order of StretchMode.
inline constexpr std::array<std::string_view, 4> kStretchModeIds{"poly", "mono", "slice", "speed"};

inline std::string_view stretchModeId(StretchMode mode) { return kStretchModeIds.at(static_cast<std::size_t>(mode)); }

using Channels = std::vector<std::vector<float>>;

// Renders frames of output in which each point's source frame plays at its target frame, reading silence outside the
// input. A render that sees cancel set returns early with what it has.
Channels renderWarped(const Channels& input, std::span<const core::WarpPoint> points, std::size_t frames,
                      StretchMode mode, double sampleRate, const std::atomic<bool>& cancel);

}  // namespace emerick::engine
