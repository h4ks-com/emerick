#include "emerick/engine/key_detection.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <numbers>
#include <vector>

using namespace emerick::engine;

namespace {

constexpr double kRate = 22050;

PitchClassWeights histogramOf(const std::vector<int>& pitchClasses) {
    PitchClassWeights weights{};
    for (const int pitchClass : pitchClasses) {
        weights.at(static_cast<std::size_t>(pitchClass)) += 1;
    }
    return weights;
}

// A sine for each midi note of each chord, one second per chord.
std::vector<std::vector<float>> progression(const std::vector<std::vector<int>>& chords) {
    std::vector<float> samples;
    for (const auto& chord : chords) {
        for (int i = 0; i < static_cast<int>(kRate); ++i) {
            double sample = 0;
            for (const int note : chord) {
                const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
                sample += std::sin(2 * std::numbers::pi * hz * i / kRate) / static_cast<double>(chord.size());
            }
            samples.push_back(static_cast<float>(sample));
        }
    }
    return {samples};
}

}  // namespace

TEST_CASE("a major scale ranks its own key first and a natural minor scale ranks the minor key") {
    const auto major = rankKeys(histogramOf({0, 2, 4, 5, 7, 9, 11, 0, 7, 4}), 3);
    REQUIRE(major.size() == 3);
    CHECK((major[0].tonic == 0 && major[0].mode == KeyMode::major));
    CHECK(major[0].confidence > major[1].confidence);

    const auto minor = rankKeys(histogramOf({9, 11, 0, 2, 4, 5, 7, 9, 0, 4, 9, 4}), 1);
    CHECK((minor[0].tonic == 9 && minor[0].mode == KeyMode::minor));
}

TEST_CASE("equal weights rank no key") {
    CHECK(rankKeys(PitchClassWeights{}, 3).empty());
    CHECK(rankKeys(histogramOf({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}), 3).empty());
}

TEST_CASE("a chord progression in G major is heard as G major") {
    const auto audio = progression({{55, 59, 62}, {60, 64, 67}, {62, 66, 69}, {55, 59, 62}});
    const auto keys = rankKeys(chromagram(audio, kRate), 3);
    REQUIRE(keys.size() == 3);
    CHECK((keys[0].tonic == 7 && keys[0].mode == KeyMode::major));
}

TEST_CASE("a progression in A minor is heard as A minor, not its relative major") {
    const auto audio = progression({{57, 60, 64}, {62, 65, 69}, {52, 56, 59}, {57, 60, 64}});
    const auto keys = rankKeys(chromagram(audio, kRate), 3);
    REQUIRE(!keys.empty());
    CHECK((keys[0].tonic == 9 && keys[0].mode == KeyMode::minor));
}

TEST_CASE("silence has no pitch classes") {
    const std::vector<std::vector<float>> silence{std::vector<float>(20000, 0.0F)};
    CHECK(rankKeys(chromagram(silence, kRate), 3).empty());
}
