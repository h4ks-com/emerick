#pragma once

#include <atomic>
#include <cstddef>
#include <span>

#include "emerick/engine/warp.hpp"

namespace emerick::engine {

// Stretches with the pitch kept through Rubber Band's R3 engine, offline, with every point as a key frame.
Channels stretchWarped(const Channels& input, std::span<const core::WarpPoint> points, std::size_t frames,
                       bool oneVoice, double sampleRate, const std::atomic<bool>& cancel);

}  // namespace emerick::engine
