#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace emerick::engine {

inline constexpr std::size_t kPitchClasses = 12;

// How much of each pitch class, from C at index 0, a piece holds.
using PitchClassWeights = std::array<double, kPitchClasses>;

enum class KeyMode : std::uint8_t { major, minor };

struct KeyCandidate {
    int tonic = 0;
    KeyMode mode = KeyMode::major;
    // The correlation from -1 to 1 between the weights and the key's Krumhansl-Kessler profile.
    double confidence = 0;
};

// The count best fitting keys, best first. All weights equal, or all zero, rank nothing.
std::vector<KeyCandidate> rankKeys(const PitchClassWeights& weights, std::size_t count);

// The spectral peaks of the channels from 100 Hz to 5 kHz summed into pitch classes by magnitude, with A at 440 Hz.
PitchClassWeights chromagram(const std::vector<std::vector<float>>& channels, double sampleRate);

}  // namespace emerick::engine
