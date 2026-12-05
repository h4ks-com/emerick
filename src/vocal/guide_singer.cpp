#include "emerick/vocal/guide_singer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "emerick/vocal/pitch_line.hpp"

namespace emerick::vocal {

namespace {

constexpr std::size_t kHarmonics = 8;
constexpr double kAttackSeconds = 0.015;
constexpr double kReleaseSeconds = 0.03;
constexpr double kLevel = 0.2;
constexpr double kSilentLevel = 1e-4;
constexpr double kGainFloor = 0.15;
constexpr std::size_t kStopCheckFrames = 4096;
constexpr double kA4 = 440.0;
constexpr double kA4Note = 69.0;
constexpr double kSemitones = 12.0;

struct Formant {
    double center;
    double width;
    double gain;
};

// The formants of an open "ah", in Hz.
constexpr std::array kFormants{Formant{.center = 700.0, .width = 130.0, .gain = 1.0},
                               Formant{.center = 1220.0, .width = 170.0, .gain = 0.5},
                               Formant{.center = 2600.0, .width = 250.0, .gain = 0.25}};

double frequencyOf(double note) { return kA4 * std::pow(2.0, (note - kA4Note) / kSemitones); }

double formantGain(double frequency) {
    double gain = kGainFloor;
    for (const Formant& formant : kFormants) {
        const double distance = (frequency - formant.center) / formant.width;
        gain += formant.gain * std::exp(-0.5 * distance * distance);
    }
    return gain;
}

std::array<double, kHarmonics> harmonicGains(double frequency, double sampleRate) {
    std::array<double, kHarmonics> gains{};
    for (std::size_t index = 0; index < kHarmonics; ++index) {
        const auto harmonic = static_cast<double>(index + 1);
        const double at = frequency * harmonic;
        gains.at(index) = at < sampleRate / 2 ? formantGain(at) / harmonic : 0.0;
    }
    return gains;
}

class GuideSinger final : public Singer {
public:
    [[nodiscard]] std::optional<SungPhrase> sing(const Phrase& phrase, const std::atomic<bool>& stop) override {
        const std::vector<double> pitch = withPitchOffset(notePitchLine(phrase), phrase);
        const auto rate = static_cast<double>(phrase.sampleRate);
        const auto frames = static_cast<std::size_t>(std::max(0.0, std::round(phrase.length * rate)));
        const double attack = 1.0 - std::exp(-1.0 / (kAttackSeconds * rate));
        const double release = 1.0 - std::exp(-1.0 / (kReleaseSeconds * rate));
        std::vector<float> samples(frames);
        double phase = 0.0;
        double level = 0.0;
        double note = std::numeric_limits<double>::quiet_NaN();
        std::array<double, kHarmonics> gains{};
        std::size_t lastStep = std::numeric_limits<std::size_t>::max();
        for (std::size_t frame = 0; frame < frames; ++frame) {
            if (frame % kStopCheckFrames == 0 && stop.load()) {
                return std::nullopt;
            }
            const auto step = static_cast<std::size_t>(static_cast<double>(frame) / rate / kCurveStep);
            const double wanted = step < pitch.size() ? pitch[step] : std::numeric_limits<double>::quiet_NaN();
            const bool voiced = std::isfinite(wanted);
            if (voiced && step != lastStep) {
                note = wanted;
                gains = harmonicGains(frequencyOf(note), rate);
                lastStep = step;
            }
            level += ((voiced ? 1.0 : 0.0) - level) * (voiced ? attack : release);
            if (!std::isfinite(note)) {
                continue;
            }
            phase = std::fmod(phase + frequencyOf(note) / rate, 1.0);
            if (level < kSilentLevel) {
                continue;
            }
            double sample = 0.0;
            for (std::size_t index = 0; index < kHarmonics; ++index) {
                sample += gains.at(index) * std::sin(2.0 * std::numbers::pi * static_cast<double>(index + 1) * phase);
            }
            samples[frame] = static_cast<float>(kLevel * level * sample);
        }
        std::vector<PhonemeTiming> phonemes;
        phonemes.reserve(phrase.notes.size());
        for (const SungNote& sung : phrase.notes) {
            phonemes.push_back(
                {.phoneme = sung.lyric.empty() ? "a" : sung.lyric, .start = sung.start, .length = sung.length});
        }
        return SungPhrase{.samples = std::move(samples),
                          .sampleRate = phrase.sampleRate,
                          .pitch = pitch,
                          .phonemes = std::move(phonemes)};
    }

    [[nodiscard]] std::string version() const override { return "guide-1"; }
};

}  // namespace

std::unique_ptr<Singer> guideSinger() { return std::make_unique<GuideSinger>(); }

}  // namespace emerick::vocal
