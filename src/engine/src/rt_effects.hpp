#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <variant>
#include <vector>

#include "emerick/engine/effects.hpp"
#include "emerick/engine/session.hpp"
#include "rt_amp.hpp"
#include "rt_biquad.hpp"
#include "rt_limiter.hpp"
#include "rt_standard_effects.hpp"

namespace emerick::engine {

inline constexpr double kButterworthQ = std::numbers::sqrt2 / 2.0;

inline float param(const EffectParams& params, auto index) { return params.at(static_cast<std::size_t>(index)); }

// A coefficient that moves a value most of the way to its target over seconds, applied once per chunk of frames.
double glideCoefficient(double seconds, Frames frames, double sampleRate);

// NOLINTBEGIN(readability-magic-numbers): the decibel and millisecond scales.
inline float dbToGain(float db) { return std::pow(10.0F, db / 20.0F); }

// A one-pole coefficient that moves a value most of the way to its target over milliseconds.
inline float timeCoefficient(float milliseconds, double sampleRate) {
    return static_cast<float>(std::exp(-1000.0 / (std::max(milliseconds, 0.01F) * sampleRate)));
}
// NOLINTEND(readability-magic-numbers)

// The loudest sample of any channel at frame.
inline float peakOf(std::span<float* const> channels, Frames frame) {
    float peak = 0.0F;
    for (float* channel : channels) {
        peak = std::max(peak, std::abs(channel[frame]));
    }
    return peak;
}

// The delay line's sample at a fractional position, which wraps around the line.
inline float readBetween(const std::vector<float>& line, double position) {
    const auto whole = static_cast<std::size_t>(std::floor(position));
    const auto fraction = static_cast<float>(position - std::floor(position));
    return std::lerp(line[whole % line.size()], line[(whole + 1) % line.size()], fraction);
}

// Each cut band cascades up to four filters for its slope, so the EQ has a fixed slot per filter and a band turning on
// never moves another band's state.
inline constexpr std::size_t kCutFilters = 4;
inline constexpr std::size_t kEqFilters = (2 * kCutFilters) + 5;

struct EqFilters {
    std::array<Biquad, kEqFilters> filters{};
    std::array<bool, kEqFilters> active{};
};

// A band's on param may sit between 0 and 1 while it fades, which scales a shelf or peak's gain and slides a cut toward
// the edge of the spectrum.
EqFilters eqFilters(const EffectParams& params, double sampleRate);

struct EffectContext {
    double sampleRate = 48000.0;
    double bpm = 120.0;
};

class Equalizer {
public:
    explicit Equalizer(std::size_t channels);
    void update(const EffectParams& params, const EffectContext& context);
    void process(std::span<float* const> channels, Frames offset, Frames frames);

private:
    EqFilters filters_;
    std::vector<std::array<BiquadState, kEqFilters>> states_;
};

class Compressor {
public:
    void update(const EffectParams& params, const EffectContext& context);
    void process(std::span<float* const> channels, Frames offset, Frames frames);
    // The most gain the last block took away, in dB.
    [[nodiscard]] float reductionDb() const { return reductionDb_; }

private:
    float threshold_ = 0.0F;
    float ratio_ = 1.0F;
    float knee_ = 0.0F;
    float makeupDb_ = 0.0F;
    float attack_ = 0.0F;
    float release_ = 0.0F;
    float envelopeDb_ = 0.0F;
    float reductionDb_ = 0.0F;
};

// The static curve: the level a compressor with this threshold, ratio and knee turns levelDb into.
float compressedDb(float levelDb, float threshold, float ratio, float knee);

class Delay {
public:
    Delay(std::size_t channels, double sampleRate);
    void update(const EffectParams& params, const EffectContext& context);
    void process(std::span<float* const> channels, Frames offset, Frames frames);

private:
    std::vector<std::vector<float>> lines_;
    std::vector<float> filtered_;
    std::size_t write_ = 0;
    double glide_ = 0.0;
    double samples_ = -1.0;
    double targetSamples_ = 0.0;
    float feedback_ = 0.0F;
    float mix_ = 0.0F;
    float damping_ = 0.0F;
};

// After Jezar's public domain Freeverb: eight damped combs into four allpasses per side, behind a pre-delay.
class Reverb {
public:
    Reverb(std::size_t channels, double sampleRate);
    void update(const EffectParams& params, const EffectContext& context);
    void process(std::span<float* const> channels, Frames offset, Frames frames);

private:
    struct Line {
        std::vector<float> buffer;
        std::size_t write = 0;
        std::size_t length = 1;
        float feedback = 0.0F;
        float filter = 0.0F;
    };
    struct Side {
        std::vector<Line> combs;
        std::vector<Line> allpasses;
    };

    float wetSample(Side& side, float input) const;

    double scale_;
    std::vector<Side> sides_;
    Line preDelay_;
    float damping_ = 0.0F;
    float mix_ = 0.0F;
};

// Delays a track's channels by a fixed number of frames, so a track whose plugins delay it less lines up with the
// slowest track. The UI thread allocates it; the audio thread only moves samples through it.
class DelayLine {
public:
    DelayLine(std::size_t channels, Frames delay);
    void process(std::span<float* const> channels, Frames frames);

private:
    std::vector<std::vector<float>> lines_;
    std::size_t position_ = 0;
};

// One insert's processor with its smoothed params. A snapshot builds it off the audio thread, and later snapshots
// share it while the insert lives, so its tails and smoothing carry across edits.
class Effect {
public:
    Effect(EffectType type, std::size_t channels, double sampleRate, Frames maxFrames);
    // Glides from the params it last played to target, and crossfades to dry when bypass turns on; a bypassed effect
    // leaves the samples untouched.
    void process(std::span<float* const> channels, Frames frames, const EffectParams& target, bool bypass, double bpm);
    // Returns and resets the most gain the effect took away since the last call. The UI thread reads it while the
    // audio thread lowers it.
    float takeReductionDb() { return reductionDb_.exchange(0.0F, std::memory_order_relaxed); }
    // The frames the effect delays its track by.
    [[nodiscard]] Frames latency() const;

private:
    bool glide(const EffectParams& target);

    EffectType type_;
    EffectContext context_;
    std::variant<Equalizer, Compressor, Delay, Reverb, Limiter, Gate, Filter, Saturation, Chorus, Utility, Amp>
        processor_;
    EffectParams current_{};
    bool primed_ = false;
    float wet_ = 1.0F;
    float glideStep_ = 1.0F;
    std::vector<std::vector<float>> dry_;
    std::atomic<float> reductionDb_{0.0F};
};

}  // namespace emerick::engine
