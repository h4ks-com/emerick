#include "emerick/engine/tempo_detection.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <cstddef>
#include <vector>

#include "emerick/engine/onsets.hpp"

using namespace emerick::engine;

namespace {

constexpr double kRate = 44100.0;
constexpr double kSeconds = 20.0;

struct Noise {
    unsigned state = 7;

    // A value from -1 to 1.
    double next() {
        state = (state * 1103515245U) + 12345U;
        return (static_cast<double>((state >> 8U) % 2001) / 1000.0) - 1.0;
    }
};

std::vector<float> noise(float level) {
    Noise source;
    std::vector<float> signal(static_cast<std::size_t>(kSeconds * kRate));
    for (float& sample : signal) {
        sample = level * static_cast<float>(source.next());
    }
    return signal;
}

void addClick(std::vector<float>& signal, double atSeconds, double level) {
    const auto start = static_cast<std::size_t>(atSeconds * kRate);
    for (std::size_t i = 0; i < 200 && start + i < signal.size(); ++i) {
        signal[start + i] +=
            static_cast<float>(level * std::exp(-static_cast<double>(i) / 30.0) * (i % 2 == 0 ? 1 : -1));
    }
}

TempoEstimate tempoOf(const std::vector<float>& signal) {
    const OnsetStrength strength = onsetStrength({signal}, kRate);
    return estimateTempo(strength.values, strength.rate);
}

bool readsAs(const TempoEstimate& estimate, double bpm) {
    const double best = estimate.candidates.front().bpm;
    return std::abs(best - bpm) < 1 || std::abs((best * 2) - bpm) < 1 || std::abs((best / 2) - bpm) < 1;
}

bool hasRelation(const TempoEstimate& estimate, TempoRelation relation) {
    return std::ranges::any_of(estimate.candidates,
                               [relation](const TempoCandidate& candidate) { return candidate.relation == relation; });
}

}  // namespace

TEST_CASE("a click track reads at its tempo or its half or double, and lists the relative") {
    const double bpm = GENERATE(90.0, 123.0, 61.5);
    std::vector<float> signal = noise(0.001F);
    for (double at = 0.3; at < kSeconds; at += 60.0 / bpm) {
        addClick(signal, at, 0.8);
    }

    const TempoEstimate estimate = tempoOf(signal);

    CAPTURE(bpm, estimate.candidates.front().bpm);
    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(readsAs(estimate, bpm));
    CHECK(estimate.candidates.front().relation == TempoRelation::best);
    CHECK(estimate.candidates.front().confidence > 0.5);
    CHECK((hasRelation(estimate, TempoRelation::half) || hasRelation(estimate, TempoRelation::twice)));
    REQUIRE(estimate.firstBeatSeconds.has_value());
    CHECK(std::abs(*estimate.firstBeatSeconds - 0.3) < 0.03);
}

TEST_CASE("a click at 123 BPM reads as 123 and lists 61.5 as its half") {
    std::vector<float> signal = noise(0.001F);
    for (double at = 0.0; at < kSeconds; at += 60.0 / 123.0) {
        addClick(signal, at, 0.8);
    }

    const TempoEstimate estimate = tempoOf(signal);

    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(std::abs(estimate.candidates.front().bpm - 123) < 1);
    CHECK(std::ranges::any_of(estimate.candidates, [](const TempoCandidate& candidate) {
        return candidate.relation == TempoRelation::half && std::abs(candidate.bpm - 61.5) < 1;
    }));
}

TEST_CASE("a swung, loose and noisy groove still reads at its beat") {
    constexpr double kBpm = 100.0;
    constexpr double kBeat = 60.0 / kBpm;
    std::vector<float> signal = noise(0.05F);
    Noise jitter{.state = 3};
    for (double at = 0.1; at < kSeconds - 1; at += kBeat) {
        addClick(signal, at + (0.01 * jitter.next()), 0.8);
        addClick(signal, at + (kBeat * 2 / 3) + (0.01 * jitter.next()), 0.4);
    }

    const TempoEstimate estimate = tempoOf(signal);

    CAPTURE(estimate.candidates.front().bpm);
    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(readsAs(estimate, kBpm));
}

TEST_CASE("silence has no tempo") {
    CHECK(tempoOf(std::vector<float>(static_cast<std::size_t>(kRate * 5))).candidates.empty());
}
