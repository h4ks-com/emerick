#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

#include "emerick/engine/warp.hpp"

namespace emerick::engine {

struct Onset {
    // Where the attack starts, in frames from the start of the signal.
    std::int64_t frame = 0;
    // The onset's spectral flux over the strongest onset's, from 0 to 1.
    double strength = 0.0;
    // How far the flux peak rises over its threshold, from 0 at the threshold to 1.
    double confidence = 0.0;
    // The pitch of the note the onset starts, when it holds one, and how periodic the note is, from 0 to 1.
    std::optional<double> pitchHz;
    double pitchConfidence = 0.0;
};

struct OnsetOptions {
    // From 0, which finds only clear attacks, to 1, which finds soft ones too.
    double sensitivity = 0.5;
    double minGapSeconds = 0.05;
    const std::atomic<bool>* cancel = nullptr;
};

// Finds the note starts in the signal by spectral flux over an adaptive threshold, then places each at the steepest
// rise of the signal's energy near the flux peak. Every channel has the same length. It finds none once cancel is set.
std::vector<Onset> detectOnsets(const Channels& channels, double sampleRate, const OnsetOptions& options = {});

struct OnsetStrength {
    std::vector<double> values;
    // The same flux from the kick and bass band alone, or empty when the strength has no bands.
    std::vector<double> lowValues;
    double valuesPerSecond = 0;
    double startSeconds = 0;
};

// The spectral flux detectOnsets picks its peaks from, and its kick and bass band.
OnsetStrength onsetStrength(const Channels& channels, double sampleRate, double startSeconds = 0);

// The stretch mode that suits the signal: slice for unpitched hits, mono for one clean voice, poly otherwise.
StretchMode recommendMode(const std::vector<Onset>& onsets, double seconds);

}  // namespace emerick::engine
