#include "emerick/engine/key_detection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

#include "emerick/engine/spectrum.hpp"

namespace emerick::engine {

namespace {

constexpr std::size_t kFrameSize = 8192;
constexpr double kLowestHz = 100;
constexpr double kHighestHz = 5000;
constexpr double kConcertA = 440;
constexpr int kConcertANote = 69;

constexpr PitchClassWeights kMajorProfile{6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
constexpr PitchClassWeights kMinorProfile{6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

double correlation(const PitchClassWeights& weights, const PitchClassWeights& profile, std::size_t tonic) {
    const double meanWeight = std::accumulate(weights.begin(), weights.end(), 0.0) / kPitchClasses;
    const double meanProfile = std::accumulate(profile.begin(), profile.end(), 0.0) / kPitchClasses;
    double cross = 0;
    double weightSpread = 0;
    double profileSpread = 0;
    for (std::size_t degree = 0; degree < kPitchClasses; ++degree) {
        const double w = weights.at((tonic + degree) % kPitchClasses) - meanWeight;
        const double p = profile.at(degree) - meanProfile;
        cross += w * p;
        weightSpread += w * w;
        profileSpread += p * p;
    }
    return weightSpread > 0 ? cross / std::sqrt(weightSpread * profileSpread) : 0.0;
}

}  // namespace

std::vector<KeyCandidate> rankKeys(const PitchClassWeights& weights, std::size_t count) {
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    const bool flat = std::ranges::all_of(weights, [&](double weight) { return weight == weights.front(); });
    if (total <= 0 || flat) {
        return {};
    }
    std::vector<KeyCandidate> keys;
    for (std::size_t tonic = 0; tonic < kPitchClasses; ++tonic) {
        keys.push_back({.tonic = static_cast<int>(tonic),
                        .mode = KeyMode::major,
                        .confidence = correlation(weights, kMajorProfile, tonic)});
        keys.push_back({.tonic = static_cast<int>(tonic),
                        .mode = KeyMode::minor,
                        .confidence = correlation(weights, kMinorProfile, tonic)});
    }
    std::ranges::stable_sort(keys, std::greater{}, &KeyCandidate::confidence);
    keys.resize(std::min(count, keys.size()));
    return keys;
}

PitchClassWeights chromagram(const std::vector<std::vector<float>>& channels, double sampleRate) {
    PitchClassWeights weights{};
    if (channels.empty() || channels.front().empty()) {
        return weights;
    }
    const std::vector<double> power = averagePower(channels, kFrameSize);
    const double binHz = sampleRate / static_cast<double>(kFrameSize);
    for (std::size_t bin = 1; bin + 1 < power.size(); ++bin) {
        const double hz = static_cast<double>(bin) * binHz;
        if (hz < kLowestHz || hz > kHighestHz || power[bin] < power[bin - 1] || power[bin] <= power[bin + 1]) {
            continue;
        }
        const long note = std::lround(kConcertANote + (12.0 * std::log2(hz / kConcertA)));
        weights.at(static_cast<std::size_t>(((note % 12) + 12) % 12)) += std::sqrt(power[bin]);
    }
    return weights;
}

}  // namespace emerick::engine
