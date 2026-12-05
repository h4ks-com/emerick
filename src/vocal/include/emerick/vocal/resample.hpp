#pragma once

#include <span>
#include <vector>

namespace emerick::vocal {

// samples at sampleRate converted to targetRate through a windowed sinc filter, which cuts what lies above the lower
// of the two Nyquist frequencies.
[[nodiscard]] std::vector<float> resampled(std::span<const float> samples, int sampleRate, int targetRate);

}  // namespace emerick::vocal
