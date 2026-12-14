#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace emerick::engine {

inline constexpr double kMinDetectedBpm = 40;
inline constexpr double kMaxDetectedBpm = 240;

// How a candidate's tempo relates to the best one's.
enum class TempoRelation : std::uint8_t { best, half, twice, other };

struct TempoCandidate {
    double bpm = 0;
    // How well the onset strength repeats at this tempo's beat and its next three multiples, from 0 to 1.
    double confidence = 0;
    TempoRelation relation = TempoRelation::other;
};

struct TempoEstimate {
    // Best first, ranked by confidence weighted toward 120 BPM. Holds the best tempo's half and double whenever they
    // lie from kMinDetectedBpm to kMaxDetectedBpm, since slow songs read as either.
    std::vector<TempoCandidate> candidates;
    // The beat of the best tempo nearest the first strong onset, in seconds from the start of the strength.
    std::optional<double> firstBeatSeconds;
};

// Estimates the tempo from an onset strength envelope sampled rate times a second, by its autocorrelation at each beat
// period. It finds no candidates for a strength that never changes, as for silence.
TempoEstimate estimateTempo(std::span<const double> strength, double rate, std::size_t count = 3);

}  // namespace emerick::engine
