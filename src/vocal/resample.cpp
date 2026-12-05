#include "emerick/vocal/resample.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace emerick::vocal {

namespace {

constexpr double kZeroCrossings = 16.0;

double sinc(double x) { return x == 0.0 ? 1.0 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x); }

double blackman(double t) {
    return 0.42 + 0.5 * std::cos(std::numbers::pi * t) + 0.08 * std::cos(2.0 * std::numbers::pi * t);
}

}  // namespace

std::vector<float> resampled(std::span<const float> samples, int sampleRate, int targetRate) {
    if (sampleRate == targetRate || samples.empty()) {
        return {samples.begin(), samples.end()};
    }
    const double ratio = static_cast<double>(targetRate) / sampleRate;
    const double cutoff = std::min(1.0, ratio);
    const double halfWidth = kZeroCrossings / cutoff;
    const auto count = static_cast<std::size_t>(std::llround(static_cast<double>(samples.size()) * ratio));
    const auto last = static_cast<std::int64_t>(samples.size()) - 1;
    std::vector<float> result(count);
    for (std::size_t index = 0; index < count; ++index) {
        const double center = static_cast<double>(index) / ratio;
        const std::int64_t first =
            std::max(std::int64_t{0}, static_cast<std::int64_t>(std::floor(center - halfWidth)) + 1);
        const std::int64_t end = std::min(last, static_cast<std::int64_t>(std::floor(center + halfWidth)));
        double sum = 0.0;
        for (std::int64_t at = first; at <= end; ++at) {
            const double distance = center - static_cast<double>(at);
            sum += samples[static_cast<std::size_t>(at)] * cutoff * sinc(cutoff * distance) *
                   blackman(distance / halfWidth);
        }
        result[index] = static_cast<float>(sum);
    }
    return result;
}

}  // namespace emerick::vocal
