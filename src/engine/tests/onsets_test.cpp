#include "emerick/engine/onsets.hpp"

#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

using namespace emerick::engine;

namespace {

constexpr double kRate = 44100.0;

std::vector<float> noiseFloor(double seconds, float level) {
    std::vector<float> signal(static_cast<std::size_t>(seconds * kRate));
    unsigned state = 11;
    for (float& sample : signal) {
        state = (state * 1103515245U) + 12345U;
        sample = level * (static_cast<float>((state >> 8U) % 2001) / 1000.0F - 1.0F);
    }
    return signal;
}

// A decaying tone that starts at the frame, as a plucked note.
void addNote(std::vector<float>& signal, double atSeconds, double hz, float level) {
    const auto start = static_cast<std::size_t>(atSeconds * kRate);
    for (std::size_t i = start; i < signal.size(); ++i) {
        const double t = static_cast<double>(i - start) / kRate;
        signal[i] += static_cast<float>(level * std::exp(-t * 6.0) * std::sin(2 * std::numbers::pi * hz * t));
    }
}

void addClick(std::vector<float>& signal, double atSeconds) {
    const auto start = static_cast<std::size_t>(atSeconds * kRate);
    for (std::size_t i = 0; i < 200 && start + i < signal.size(); ++i) {
        signal[start + i] += static_cast<float>(0.8 * std::exp(-static_cast<double>(i) / 30.0) * (i % 2 == 0 ? 1 : -1));
    }
}

}  // namespace

TEST_CASE("clicks at known times are found within 5 ms") {
    const std::vector<double> times{0.25, 0.61, 1.0, 1.37, 1.52, 2.2};
    std::vector<float> signal = noiseFloor(2.6, 0.001F);
    for (const double time : times) {
        addClick(signal, time);
    }
    const std::vector<Onset> onsets = detectOnsets({signal}, kRate);
    REQUIRE(onsets.size() == times.size());
    for (std::size_t i = 0; i < times.size(); ++i) {
        CHECK(std::abs((static_cast<double>(onsets[i].frame) / kRate) - times[i]) < 0.005);
        CHECK(onsets[i].confidence > 0.0);
    }
}

TEST_CASE("a cancelled detection finds no onsets") {
    std::vector<float> signal = noiseFloor(2.6, 0.001F);
    addClick(signal, 1.0);
    const std::atomic<bool> cancel{true};
    CHECK(detectOnsets({signal}, kRate, {.cancel = &cancel}).empty());
}

TEST_CASE("plucked notes are found with their pitch and a recommended mono mode") {
    const std::vector<double> times{0.2, 0.7, 1.1, 1.65};
    const std::vector<double> pitches{220.0, 246.94, 261.63, 293.66};
    std::vector<float> signal = noiseFloor(2.2, 0.0005F);
    for (std::size_t i = 0; i < times.size(); ++i) {
        addNote(signal, times[i], pitches[i], 0.5F);
    }
    const std::vector<Onset> onsets = detectOnsets({signal, signal}, kRate);
    REQUIRE(onsets.size() == times.size());
    for (std::size_t i = 0; i < times.size(); ++i) {
        CHECK(std::abs((static_cast<double>(onsets[i].frame) / kRate) - times[i]) < 0.005);
        REQUIRE(onsets[i].pitchHz.has_value());
        CHECK(*onsets[i].pitchHz == Catch::Approx(pitches[i]).epsilon(0.01));
    }
    CHECK(recommendMode(onsets, 2.2) == StretchMode::mono);
}

TEST_CASE("unpitched hits recommend slice mode, and silence finds nothing") {
    std::vector<float> signal = noiseFloor(2.0, 0.0005F);
    for (int i = 0; i < 8; ++i) {
        addClick(signal, 0.1 + (0.23 * i));
    }
    CHECK(recommendMode(detectOnsets({signal}, kRate), 2.0) == StretchMode::slice);
    CHECK(detectOnsets({std::vector<float>(44100, 0.0F)}, kRate).empty());
}

TEST_CASE("a lower sensitivity drops the soft notes") {
    std::vector<float> signal = noiseFloor(2.0, 0.0005F);
    addNote(signal, 0.3, 220.0, 0.6F);
    addNote(signal, 1.0, 330.0, 0.6F);
    addNote(signal, 1.5, 440.0, 0.02F);
    const auto found = [&](double sensitivity) {
        return detectOnsets({signal}, kRate, {.sensitivity = sensitivity}).size();
    };
    CHECK(found(0.9) == 3);
    CHECK(found(0.0) == 2);
}
