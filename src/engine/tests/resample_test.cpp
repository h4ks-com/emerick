#include "emerick/engine/resample.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <numbers>
#include <vector>

using namespace emerick::engine;
using Catch::Approx;

namespace {

std::vector<float> sine(double hertz, int sampleRate, int count) {
    std::vector<float> samples(static_cast<std::size_t>(count));
    for (std::size_t index = 0; index < samples.size(); ++index) {
        samples[index] =
            static_cast<float>(std::sin(2.0 * std::numbers::pi * hertz * static_cast<double>(index) / sampleRate));
    }
    return samples;
}

int upwardCrossings(const std::vector<float>& samples) {
    int crossings = 0;
    for (std::size_t index = 1; index < samples.size(); ++index) {
        crossings += samples[index - 1] < 0.0F && samples[index] >= 0.0F ? 1 : 0;
    }
    return crossings;
}

}  // namespace

TEST_CASE("resampling keeps the length in seconds, the pitch and the level of a tone") {
    const std::vector<float> tone = resampled(sine(1000.0, 44100, 44100), 44100, 48000);
    CHECK(tone.size() == 48000);
    CHECK(std::abs(upwardCrossings(tone) - 1000) <= 1);
    CHECK(tone[24000] == Approx(std::sin(2.0 * std::numbers::pi * 1000.0 * 0.5)).margin(0.01));
    CHECK(resampled(std::vector<float>{0.5F}, 44100, 44100) == std::vector<float>{0.5F});
}
