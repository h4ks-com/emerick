#include "selection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"

namespace emerick::drummer {

namespace {

constexpr double kNearestStyleWeight = 0.5;
constexpr double kOtherStyleWeight = 0.25;
constexpr std::size_t kEnoughPatterns = 48;
constexpr double kComplexitySpread = 0.12;
// The render scales every pattern to the loudness asked for, so the loudness only leans the choice toward patterns
// played that hard.
constexpr double kLoudnessSpread = 0.3;
// The share of the song's tempo by which a pattern's source tempo may differ while it still fits well.
constexpr double kTempoSpread = 0.2;
constexpr core::Meter kCommonTime{};

std::vector<Candidate> candidatesIn(const Library& library, PatternKind kind, Style style, core::Meter meter) {
    std::array<std::vector<std::size_t>, kStyleCount> byStyle;
    for (std::size_t at = 0; at < library.patterns.size(); ++at) {
        const Pattern& pattern = library.patterns[at];
        if (pattern.kind == kind && pattern.meter == meter) {
            byStyle.at(index(pattern.style)).push_back(at);
        }
    }
    std::vector<Candidate> candidates;
    std::array<bool, kStyleCount> taken{};
    const auto take = [&](Style from, double weight) {
        if (std::exchange(taken.at(index(from)), true) || candidates.size() >= kEnoughPatterns) {
            return;
        }
        for (const std::size_t at : byStyle.at(index(from))) {
            candidates.push_back({at, weight});
        }
    };
    take(style, 1.0);
    for (const Style near : nearestStyles(style)) {
        take(near, kNearestStyleWeight);
    }
    for (std::size_t other = 0; other < kStyleCount; ++other) {
        take(static_cast<Style>(other), kOtherStyleWeight);
    }
    return candidates;
}

}  // namespace

std::vector<Candidate> candidatesFor(const Library& library, PatternKind kind, Style style, core::Meter meter) {
    std::vector<Candidate> candidates = candidatesIn(library, kind, style, meter);
    return candidates.empty() ? candidatesIn(library, kind, style, kCommonTime) : candidates;
}

double closeness(const Pattern& pattern, double complexity, double loudness) {
    const double complexityGap = pattern.complexity - complexity;
    const double loudnessGap = pattern.loudness - loudness;
    return std::exp(-(complexityGap * complexityGap) / (2.0 * kComplexitySpread * kComplexitySpread) -
                    (loudnessGap * loudnessGap) / (2.0 * kLoudnessSpread * kLoudnessSpread));
}

double tempoFit(const Pattern& pattern, double bpm) {
    if (pattern.bpm <= 0 || bpm <= 0.0) {
        return 1.0;
    }
    const double gap = (pattern.bpm - bpm) / bpm;
    return std::exp(-(gap * gap) / (2.0 * kTempoSpread * kTempoSpread));
}

std::size_t pickAt(std::span<const double> weights, double unit) {
    if (weights.empty()) {
        throw std::invalid_argument("pickAt needs at least one weight");
    }
    const double target = unit * std::ranges::fold_left(weights, 0.0, std::plus{});
    double sum = 0.0;
    for (std::size_t at = 0; at < weights.size(); ++at) {
        sum += weights[at];
        if (target < sum) {
            return at;
        }
    }
    return weights.size() - 1;
}

}  // namespace emerick::drummer
