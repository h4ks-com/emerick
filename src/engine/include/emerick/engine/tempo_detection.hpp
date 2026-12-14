#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "emerick/engine/onsets.hpp"

namespace emerick::engine {

inline constexpr double kMinDetectedBpm = 40;
inline constexpr double kMaxDetectedBpm = 240;
inline constexpr double kTempoPriorBpm = 120;

enum class TempoRelation : std::uint8_t { best, half, twice, other };

struct TempoCandidate {
    double bpm = 0;
    // How well the onset strength repeats at this tempo's beat and its next three multiples, from 0 to 1.
    double confidence = 0;
    TempoRelation relation = TempoRelation::other;
};

struct TempoEstimate {
    // Best first, ranked by confidence weighted toward kTempoPriorBpm. Holds the best tempo's half and double whenever
    // the strength is long enough to measure them, since slow songs read as either.
    std::vector<TempoCandidate> candidates;
    // The beat of the best tempo nearest the first strong onset.
    std::optional<double> firstBeatSeconds;
};

// Estimates the tempo from the autocorrelation of the onset strength at each beat period from kMinDetectedBpm to
// kMaxDetectedBpm. It finds no candidates for a strength that never changes, as for silence.
TempoEstimate estimateTempo(const OnsetStrength& strength, std::size_t count = 3);

struct Hit {
    double seconds = 0;
    double weight = 1;
};

// A bump about 25 ms wide per hit, so hits played a little off the beat still line up.
OnsetStrength strengthFromHits(std::span<const Hit> hits);

}  // namespace emerick::engine
