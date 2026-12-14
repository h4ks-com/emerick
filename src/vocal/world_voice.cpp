#include "world_voice.hpp"

#include <world/cheaptrick.h>
#include <world/d4c.h>
#include <world/dio.h>
#include <world/stonemask.h>
#include <world/synthesis.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <ranges>

#include "emerick/engine/resample.hpp"
#include "emerick/engine/sound_file.hpp"

namespace emerick::vocal {

namespace {

// WORLD reads a spectrogram as one pointer per frame.
template <typename Value>
std::vector<Value*> rows(std::span<Value> flat, std::size_t bins) {
    return std::views::iota(std::size_t{0}, flat.size() / bins) |
           std::views::transform([&](std::size_t frame) { return flat.data() + frame * bins; }) |
           std::ranges::to<std::vector>();
}

std::vector<double> readMono(const std::filesystem::path& file, int& sampleRate) {
    SF_INFO info{};
    const engine::SndFile sound(engine::openSoundFile(file, SFM_READ, &info));
    if (!sound || info.channels < 1) {
        throw SingError("Cannot read the voice sample " + file.string());
    }
    std::vector<double> interleaved(static_cast<std::size_t>(info.frames * info.channels));
    const sf_count_t frames = sf_readf_double(sound.get(), interleaved.data(), info.frames);
    const auto channels = static_cast<std::size_t>(info.channels);
    sampleRate = info.samplerate;
    return std::views::iota(std::size_t{0}, static_cast<std::size_t>(frames)) |
           std::views::transform([&](std::size_t frame) {
               double sum = 0.0;
               for (std::size_t channel = 0; channel < channels; ++channel) {
                   sum += interleaved[frame * channels + channel];
               }
               return sum / static_cast<double>(channels);
           }) |
           std::ranges::to<std::vector>();
}

}  // namespace

WorldFrames analyzeRecording(const std::filesystem::path& file, int sampleRate) {
    int recordedRate = sampleRate;
    const std::vector<double> recorded = readMono(file, recordedRate);
    const std::vector<float> narrowed =
        recorded | std::views::transform([](double sample) { return static_cast<float>(sample); }) |
        std::ranges::to<std::vector>();
    const std::vector<double> samples =
        engine::resampled(narrowed, recordedRate, sampleRate) | std::ranges::to<std::vector<double>>();
    const int length = static_cast<int>(samples.size());

    DioOption dio{};
    InitializeDioOption(&dio);
    dio.frame_period = kFramePeriodMs;
    const int frameCount = GetSamplesForDIO(sampleRate, length, kFramePeriodMs);
    std::vector<double> times(static_cast<std::size_t>(frameCount));
    std::vector<double> rough(times.size());
    Dio(samples.data(), length, sampleRate, &dio, times.data(), rough.data());

    WorldFrames frames{.sampleRate = sampleRate,
                       .fftSize = 0,
                       .f0 = std::vector<double>(times.size()),
                       .spectrogram = {},
                       .aperiodicity = {}};
    StoneMask(samples.data(), length, sampleRate, times.data(), rough.data(), frameCount, frames.f0.data());

    CheapTrickOption cheapTrick{};
    InitializeCheapTrickOption(sampleRate, &cheapTrick);
    frames.fftSize = cheapTrick.fft_size;
    frames.spectrogram.resize(times.size() * frames.bins());
    frames.aperiodicity.resize(frames.spectrogram.size());
    std::vector<double*> envelope = rows(std::span(frames.spectrogram), frames.bins());
    CheapTrick(samples.data(), length, sampleRate, times.data(), frames.f0.data(), frameCount, &cheapTrick,
               envelope.data());
    D4COption d4c{};
    InitializeD4COption(&d4c);
    std::vector<double*> aperiodicity = rows(std::span(frames.aperiodicity), frames.bins());
    D4C(samples.data(), length, sampleRate, times.data(), frames.f0.data(), frameCount, frames.fftSize, &d4c,
        aperiodicity.data());
    return frames;
}

std::vector<double> synthesize(const WorldFrames& frames, std::size_t sampleCount) {
    std::vector<double> samples(sampleCount);
    const std::vector<const double*> envelope = rows(std::span(frames.spectrogram), frames.bins());
    const std::vector<const double*> aperiodicity = rows(std::span(frames.aperiodicity), frames.bins());
    Synthesis(frames.f0.data(), static_cast<int>(frames.f0.size()), envelope.data(), aperiodicity.data(),
              frames.fftSize, kFramePeriodMs, frames.sampleRate, static_cast<int>(sampleCount), samples.data());
    return samples;
}

}  // namespace emerick::vocal
