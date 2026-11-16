#pragma once

#include <algorithm>
#include <cmath>

#include "emerick/core/time.hpp"

namespace emerick::core {

inline constexpr double kStraightSwing = 50.0;
inline constexpr double kMaxSwing = 100.0;

// How far swing moves a grid step. Swing from 0 to 100 places every odd step at swing / 50 grid steps after the step
// before it: 50 is straight, 66.7 a triplet feel and 75 dotted.
inline Ticks swingOffset(Ticks step, Ticks grid, double swing) {
    if (step % 2 == 0) {
        return 0;
    }
    return std::llround(static_cast<double>(grid) * (std::clamp(swing, 0.0, kMaxSwing) / kStraightSwing - 1.0));
}

}  // namespace emerick::core
