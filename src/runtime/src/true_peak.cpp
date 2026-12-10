#include "true_peak.hpp"

#include <cmath>
#include <numbers>

namespace emerick::engine {

InterpolationTaps interpolationTaps() {
    InterpolationTaps taps{};
    for (std::size_t phase = 0; phase < kOversampling; ++phase) {
        for (std::size_t tap = 0; tap < kTapsPerPhase; ++tap) {
            const double t = static_cast<double>(tap) - kHalfTaps +
                             (static_cast<double>(phase) / static_cast<double>(kOversampling));
            const double sinc = t == 0 ? 1 : std::sin(std::numbers::pi * t) / (std::numbers::pi * t);
            const double window = 0.5 * (1 + std::cos(std::numbers::pi * t / kHalfTaps));
            taps[phase][tap] = sinc * window;
        }
    }
    return taps;
}

}  // namespace emerick::engine
