#pragma once

#include <span>
#include <vector>

namespace emerick::vocal {

// samples at fromRate converted to toRate through a windowed sinc filter, which cuts what lies above the lower
// of the two Nyquist frequencies.
[[nodiscard]] std::vector<float> resampled(std::span<const float> samples, int fromRate, int toRate);

}  // namespace emerick::vocal
