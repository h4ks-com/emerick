#include "emerick/engine/tempo_detection.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

#include "emerick/engine/onsets.hpp"

using namespace emerick::engine;

namespace {

constexpr double kRate = 44100.0;
constexpr double kSeconds = 20.0;

struct Noise {
    unsigned state = 7;

    double nextUnit() {
        state = (state * 1103515245U) + 12345U;
        return (static_cast<double>((state >> 8U) % 2001) / 1000.0) - 1.0;
    }
};

std::vector<float> noise(float level) {
    Noise source;
    std::vector<float> signal(static_cast<std::size_t>(kSeconds * kRate));
    for (float& sample : signal) {
        sample = level * static_cast<float>(source.nextUnit());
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

TempoEstimate tempoOf(const std::vector<float>& signal) { return estimateTempo(onsetStrength({signal}, kRate)); }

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

TEST_CASE("a beat whose first click is at sample 0 reads its first beat at 0") {
    const double offbeat = GENERATE(0.0, 0.5);
    constexpr double kBeat = 0.6;
    std::vector<float> signal = noise(0.001F);
    for (double at = 0.0; at < kSeconds; at += kBeat) {
        addClick(signal, at, 0.8);
        addClick(signal, at + (kBeat / 2), offbeat);
    }

    const TempoEstimate estimate = tempoOf(signal);

    CAPTURE(offbeat);
    REQUIRE(estimate.firstBeatSeconds.has_value());
    CHECK(*estimate.firstBeatSeconds < 0.03);
}

TEST_CASE("low thumps on the beat set the first beat over louder broadband clicks between them") {
    constexpr double kBeat = 0.5;
    constexpr double kFirstThump = 0.4;
    std::vector<float> signal = noise(0.001F);
    Noise burst{.state = 11};
    for (double at = kFirstThump; at < kSeconds; at += kBeat) {
        const auto thump = static_cast<std::size_t>(at * kRate);
        for (std::size_t i = 0; i < 8000 && thump + i < signal.size(); ++i) {
            const double seconds = static_cast<double>(i) / kRate;
            signal[thump + i] +=
                static_cast<float>(0.4 * std::exp(-seconds / 0.06) * std::sin(2 * std::numbers::pi * 55 * seconds));
        }
        const auto click = static_cast<std::size_t>((at + (kBeat / 2)) * kRate);
        for (std::size_t i = 0; i < 400 && click + i < signal.size(); ++i) {
            signal[click + i] += static_cast<float>(0.9 * std::exp(-static_cast<double>(i) / 80.0) * burst.nextUnit());
        }
    }

    const TempoEstimate estimate = tempoOf(signal);

    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(readsAs(estimate, 60 / kBeat));
    REQUIRE(estimate.firstBeatSeconds.has_value());
    CHECK(std::abs(*estimate.firstBeatSeconds - kFirstThump) < 0.03);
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
        addClick(signal, at + (0.01 * jitter.nextUnit()), 0.8);
        addClick(signal, at + (kBeat * 2 / 3) + (0.01 * jitter.nextUnit()), 0.4);
    }

    const TempoEstimate estimate = tempoOf(signal);

    CAPTURE(estimate.candidates.front().bpm);
    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(readsAs(estimate, kBpm));
}

TEST_CASE("a strength too short to hold the half tempo's beat leaves the half out") {
    std::vector<double> strength(190, 0.0);
    for (std::size_t at = 0; at < strength.size(); at += 50) {
        strength[at] = 1.0;
    }

    const TempoEstimate estimate = estimateTempo({.values = strength, .valuesPerSecond = 100});

    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(std::abs(estimate.candidates.front().bpm - 120) < 1);
    CHECK_FALSE(hasRelation(estimate, TempoRelation::half));
    CHECK(std::ranges::none_of(estimate.candidates,
                               [](const TempoCandidate& candidate) { return candidate.confidence == 0; }));
}

TEST_CASE("hits played up to 20 ms off a 90 BPM beat read at 90 with a usable confidence and first beat") {
    Noise jitter{.state = 5};
    std::vector<Hit> hits;
    for (int beat = 0; beat < 24; ++beat) {
        hits.push_back({.seconds = 1.5 + (beat * 60.0 / 90.0) + (0.02 * jitter.nextUnit()), .weight = 0.8});
    }

    const TempoEstimate estimate = estimateTempo(strengthFromHits(hits));

    REQUIRE_FALSE(estimate.candidates.empty());
    CHECK(std::abs(estimate.candidates.front().bpm - 90) < 1);
    CHECK(estimate.candidates.front().confidence > 0.5);
    REQUIRE(estimate.firstBeatSeconds.has_value());
    CHECK(std::abs(*estimate.firstBeatSeconds - hits.front().seconds) < 0.03);
}

TEST_CASE("the strength of hits starts before the first hit and peaks on each") {
    const std::vector<Hit> hits{{.seconds = 2.0, .weight = 1.0}, {.seconds = 2.5, .weight = 0.5}};

    const OnsetStrength strength = strengthFromHits(hits);

    REQUIRE(strength.startSeconds < 2.0);
    const auto peakAt = [&](double seconds) {
        return strength.values.at(
            static_cast<std::size_t>(std::lround((seconds - strength.startSeconds) * strength.valuesPerSecond)));
    };
    CHECK(peakAt(2.0) > 0.99);
    CHECK(peakAt(2.5) > 0.49);
    CHECK(peakAt(2.25) < 0.01);
    CHECK(strengthFromHits({}).values.empty());
}

TEST_CASE("silence has no tempo") {
    CHECK(tempoOf(std::vector<float>(static_cast<std::size_t>(kRate * 5))).candidates.empty());
}
