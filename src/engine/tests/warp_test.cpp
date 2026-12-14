#include "emerick/engine/warp.hpp"

#include <algorithm>
#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

#include "emerick/engine/pitch.hpp"

using Catch::Approx;
using namespace emerick::engine;

namespace {

constexpr double kRate = 44100.0;
const std::atomic<bool> kNever{false};

std::vector<float> sine(double hz, double seconds) {
    std::vector<float> signal(static_cast<std::size_t>(seconds * kRate));
    for (std::size_t i = 0; i < signal.size(); ++i) {
        signal[i] = static_cast<float>(0.5 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    }
    return signal;
}

// A short decaying burst at each time over a quiet tone, so every hit has a sharp, findable peak.
std::vector<float> hits(const std::vector<double>& times, double seconds) {
    std::vector<float> signal = sine(110.0, seconds);
    std::ranges::transform(signal, signal.begin(), [](float sample) { return sample * 0.05F; });
    for (const double time : times) {
        const auto start = static_cast<std::size_t>(time * kRate);
        for (std::size_t i = 0; i < 400; ++i) {
            signal[start + i] +=
                static_cast<float>(0.9 * std::exp(-static_cast<double>(i) / 60.0) * std::sin(static_cast<double>(i)));
        }
    }
    return signal;
}

double peakSecondsNear(const std::vector<float>& signal, double seconds) {
    const auto from = static_cast<std::size_t>((seconds - 0.02) * kRate);
    const auto to = static_cast<std::size_t>((seconds + 0.02) * kRate);
    const auto peak = std::max_element(signal.begin() + static_cast<std::ptrdiff_t>(from),
                                       signal.begin() + static_cast<std::ptrdiff_t>(to),
                                       [](float a, float b) { return std::abs(a) < std::abs(b); });
    return static_cast<double>(peak - signal.begin()) / kRate;
}

double centsAt(const std::vector<float>& signal, double seconds, double expectedHz) {
    const auto start = static_cast<std::size_t>(seconds * kRate);
    const auto pitch = detectPitch(std::span{signal}.subspan(start, 4096), kRate);
    REQUIRE(pitch.has_value());
    return 1200 * std::log2(pitch->hz / expectedHz);
}

}  // namespace

TEST_CASE("warp points must rise in both source and target") {
    CHECK_FALSE(warpError(std::vector<WarpPoint>{{0, 0}, {100, 120}}).has_value());
    CHECK(warpError(std::vector<WarpPoint>{{0, 0}, {100, 0}}).has_value());
    CHECK(warpError(std::vector<WarpPoint>{{100, 0}, {50, 10}}).has_value());
}

TEST_CASE("a warp map plays the audio at its own speed outside its points and stretches between them") {
    const std::vector<WarpPoint> points{{1000, 1100}, {2000, 2600}};
    CHECK(segmentRatios(points) == std::vector<double>{1.5});
    CHECK(sourceAt(points, 600) == Approx(500));
    CHECK(sourceAt(points, 1850) == Approx(1500));
    CHECK(sourceAt(points, 3600) == Approx(3000));
    CHECK(targetAt(points, sourceAt(points, 2222)) == Approx(2222));
    CHECK(sourceAt({}, 42) == Approx(42));
}

TEST_CASE("a stretched 440 Hz sine stays within 5 cents") {
    const std::vector<float> input = sine(440.0, 2.0);
    const std::vector<WarpPoint> points{{0, 0}, {kRate, 1.25 * kRate}};
    for (const StretchMode mode : {StretchMode::poly, StretchMode::mono}) {
        const Channels output =
            renderWarped({input}, points, static_cast<std::size_t>(2.25 * kRate), mode, kRate, kNever);
        CHECK(std::abs(centsAt(output[0], 0.5, 440.0)) < 5.0);
        CHECK(std::abs(centsAt(output[0], 1.6, 440.0)) < 5.0);
    }
}

TEST_CASE("stretched audio lands each warp point where it was asked within 2 ms") {
    const std::vector<double> times{0.5, 1.0, 1.5, 2.0};
    const std::vector<double> moved{0.52, 0.97, 1.53, 2.0};
    const std::vector<float> input = hits(times, 2.5);
    std::vector<WarpPoint> points;
    for (std::size_t i = 0; i < times.size(); ++i) {
        points.push_back({times[i] * kRate, moved[i] * kRate});
    }
    const Channels output = renderWarped({input, input}, points, input.size(), StretchMode::poly, kRate, kNever);
    for (std::size_t i = 0; i < times.size(); ++i) {
        const double offset = peakSecondsNear(input, times[i]) - times[i];
        CHECK(std::abs(peakSecondsNear(output[1], moved[i]) - offset - moved[i]) < 0.002);
    }
}

TEST_CASE("slice mode keeps every sample of each attack and fades the piece before it out") {
    const std::vector<float> input = hits({0.5, 1.0}, 1.5);
    const std::vector<WarpPoint> points{{0.5 * kRate, 0.53 * kRate}, {1.0 * kRate, 0.98 * kRate}};
    const Channels output = renderWarped({input}, points, input.size(), StretchMode::slice, kRate, kNever);
    for (const WarpPoint& point : points) {
        for (std::size_t i = 0; i < 400; ++i) {
            CHECK(output[0][static_cast<std::size_t>(point.target) + i] ==
                  input[static_cast<std::size_t>(point.source) + i]);
        }
        CHECK(output[0][static_cast<std::size_t>(point.target) - 1] == 0.0F);
    }
    CHECK(output[0][static_cast<std::size_t>(0.2 * kRate)] == input[static_cast<std::size_t>(0.17 * kRate)]);
}

TEST_CASE("speed mode resamples, so the pitch follows the stretch") {
    const std::vector<float> input = sine(440.0, 1.0);
    const std::vector<WarpPoint> points{{0, 0}, {kRate / 2, kRate}};
    const Channels output =
        renderWarped({input}, points, static_cast<std::size_t>(kRate), StretchMode::speed, kRate, kNever);
    CHECK(std::abs(centsAt(output[0], 0.3, 220.0)) < 2.0);
}
