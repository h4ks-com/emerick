#include "emerick/vocal/guide_singer.hpp"

#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

using namespace emerick::vocal;

namespace {

constexpr int kRate = 44100;

double frequencyOf(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

// How strongly the samples hold a sine at frequency, against how loud they are.
double share(std::span<const float> samples, double frequency) {
    double real = 0.0;
    double imaginary = 0.0;
    double energy = 0.0;
    for (std::size_t index = 0; index < samples.size(); ++index) {
        const double angle = 2.0 * std::numbers::pi * frequency * static_cast<double>(index) / kRate;
        real += samples[index] * std::cos(angle);
        imaginary += samples[index] * std::sin(angle);
        energy += samples[index] * samples[index];
    }
    return std::hypot(real, imaginary) / std::sqrt(energy * static_cast<double>(samples.size()));
}

double rms(std::span<const float> samples) {
    double energy = 0.0;
    for (const float sample : samples) {
        energy += sample * sample;
    }
    return std::sqrt(energy / static_cast<double>(samples.size()));
}

}  // namespace

TEST_CASE("the guide singer hums each note at its pitch and stays silent in rests") {
    const Phrase phrase{.notes = {{.start = 0.1, .length = 0.4, .pitch = 57, .lyric = "la", .phonemes = {}},
                                  {.start = 0.9, .length = 0.4, .pitch = 64, .lyric = "lu", .phonemes = {}}},
                        .length = 1.5,
                        .pitchOffset = {},
                        .language = {},
                        .sampleRate = kRate};
    const std::atomic<bool> stop{false};
    const auto sung = guideSinger()->sing(phrase, stop);
    REQUIRE(sung);
    REQUIRE(sung->samples.size() == static_cast<std::size_t>(1.5 * kRate));
    CHECK(sung->sampleRate == kRate);
    const std::span<const float> samples{sung->samples};
    const std::span<const float> first = samples.subspan(static_cast<std::size_t>(0.2 * kRate), kRate / 5);
    const std::span<const float> second = samples.subspan(static_cast<std::size_t>(1.0 * kRate), kRate / 5);
    CHECK(share(first, frequencyOf(57)) > 3 * share(first, frequencyOf(64)));
    CHECK(share(second, frequencyOf(64)) > 3 * share(second, frequencyOf(57)));
    CHECK(rms(first) > 0.01);
    CHECK(rms(samples.subspan(static_cast<std::size_t>(0.75 * kRate), kRate / 20)) < 0.001);
    CHECK(rms(samples.first(kRate / 20)) < 0.001);
    REQUIRE(sung->pitch.size() == 300);
    CHECK(sung->pitch[60] == 57.0);
    CHECK(std::isnan(sung->pitch[140]));
    REQUIRE(sung->phonemes.size() == 2);
    CHECK(sung->phonemes[1].phoneme == "lu");
}

TEST_CASE("the guide singer bends with the pitch offset and stops when asked") {
    Phrase phrase{.notes = {{.start = 0.0, .length = 1.0, .pitch = 60, .lyric = "a", .phonemes = {}}},
                  .length = 1.0,
                  .pitchOffset = std::vector<double>(200, 200.0),
                  .language = {},
                  .sampleRate = kRate};
    std::atomic<bool> stop{false};
    const auto sung = guideSinger()->sing(phrase, stop);
    REQUIRE(sung);
    CHECK(sung->pitch[100] == Catch::Approx(62.0));
    const std::span<const float> bent = std::span<const float>{sung->samples}.subspan(kRate / 4, kRate / 5);
    CHECK(share(bent, frequencyOf(62)) > 3 * share(bent, frequencyOf(60)));

    stop = true;
    CHECK_FALSE(guideSinger()->sing(phrase, stop));
}
