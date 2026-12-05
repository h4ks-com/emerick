#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <vector>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// WORLD frames sit one curve step apart, so frame k of a phrase lines up with step k of its pitch line.
inline constexpr double kFramePeriodMs = kCurveStep * 1000.0;

// The WORLD parameters of a voice recording, one frame per kCurveStep: F0 in Hz (0 where unvoiced), and per frame
// fftSize / 2 + 1 bins of spectral envelope and of aperiodicity.
struct WorldFrames {
    int sampleRate = 44100;
    int fftSize = 0;
    std::vector<double> f0;
    std::vector<double> spectrogram;
    std::vector<double> aperiodicity;

    [[nodiscard]] std::size_t bins() const { return (static_cast<std::size_t>(fftSize) / 2) + 1; }
    [[nodiscard]] double seconds() const { return static_cast<double>(f0.size()) * kCurveStep; }
};

// The recording in file, mixed to mono and resampled to sampleRate, analyzed with WORLD; throws SingError when it
// cannot read the file.
[[nodiscard]] WorldFrames analyzeRecording(const std::filesystem::path& file, int sampleRate);

// sampleCount samples synthesized from frames, which are all at one sample rate and FFT size.
[[nodiscard]] std::vector<double> synthesize(const WorldFrames& frames, std::size_t sampleCount);

// samples at from Hz resampled to to Hz with a windowed sinc.
[[nodiscard]] std::vector<double> resample(std::span<const double> samples, int from, int to);

}  // namespace emerick::vocal
