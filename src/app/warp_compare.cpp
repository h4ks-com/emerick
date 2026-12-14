#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <vector>

#include "emerick/app/warp_plan.hpp"
#include "emerick/engine/onsets.hpp"

namespace emerick::app {

namespace {

constexpr double kAttackSeconds = 0.01;
constexpr double kBodySeconds = 0.05;
// Notes in the render pair with notes of the clip as it played before when they lie this close on the timeline.
constexpr double kPairSeconds = 0.1;
constexpr double kSilentLevel = 1e-12;

double levelDb(double meanSquare) { return 10.0 * std::log10(meanSquare + kSilentLevel); }

double meanSquare(const engine::Channels& channels, std::size_t from, std::size_t to) {
    double sum = 0.0;
    std::size_t count = 0;
    for (const std::vector<float>& channel : channels) {
        for (std::size_t i = from; i < std::min(to, channel.size()); ++i) {
            sum += static_cast<double>(channel[i]) * channel[i];
            ++count;
        }
    }
    return count == 0 ? 0.0 : sum / static_cast<double>(count);
}

double peakSquare(const engine::Channels& channels, std::size_t from, std::size_t to) {
    double peak = 0.0;
    for (const std::vector<float>& channel : channels) {
        for (std::size_t i = from; i < std::min(to, channel.size()); ++i) {
            peak = std::max(peak, static_cast<double>(channel[i]) * channel[i]);
        }
    }
    return peak;
}

double meanAttackPeakOverBodyDb(const engine::Channels& channels, const std::vector<engine::Onset>& onsets,
                                double sampleRate) {
    if (onsets.empty()) {
        return 0.0;
    }
    const auto attack = static_cast<std::size_t>(kAttackSeconds * sampleRate);
    const auto body = static_cast<std::size_t>(kBodySeconds * sampleRate);
    const double sum = std::ranges::fold_left(onsets | std::views::transform([&](const engine::Onset& onset) {
                                                  const auto at = static_cast<std::size_t>(onset.frame);
                                                  return levelDb(peakSquare(channels, at, at + attack)) -
                                                         levelDb(meanSquare(channels, at + attack, at + body));
                                              }),
                                              0.0, std::plus{});
    return sum / static_cast<double>(onsets.size());
}

double meanAbsOffsetMs(const std::vector<engine::Onset>& onsets, double sampleRate, double startSec, const Grid& grid,
                       const core::TempoMap& tempo) {
    if (onsets.empty()) {
        return 0.0;
    }
    const double sum = std::ranges::fold_left(
        onsets | std::views::transform([&](const engine::Onset& onset) {
            return std::abs(gridOffsetMs(startSec + (static_cast<double>(onset.frame) / sampleRate), grid, tempo));
        }),
        0.0, std::plus{});
    return sum / static_cast<double>(onsets.size());
}

std::optional<double> medianPitchDrift(const std::vector<engine::Onset>& before,
                                       const std::vector<engine::Onset>& after, double sampleRate) {
    std::vector<double> drifts;
    for (const engine::Onset& note : after) {
        const auto nearest = std::ranges::min_element(
            before, {}, [&](const engine::Onset& other) { return std::abs(other.frame - note.frame); });
        if (nearest == before.end() ||
            static_cast<double>(std::abs(nearest->frame - note.frame)) > kPairSeconds * sampleRate) {
            continue;
        }
        if (const auto pitch = note.pitchHz, earlier = nearest->pitchHz; pitch && earlier) {
            drifts.push_back(1200.0 * std::log2(*pitch / *earlier));
        }
    }
    if (drifts.empty()) {
        return std::nullopt;
    }
    const auto middle = drifts.begin() + static_cast<std::ptrdiff_t>(drifts.size() / 2);
    std::ranges::nth_element(drifts, middle);
    return *middle;
}

std::size_t frames(const engine::Channels& channels) { return channels.empty() ? 0 : channels.front().size(); }

}  // namespace

WarpComparison compareWarp(const engine::Channels& before, const engine::Channels& after, double sampleRate,
                           double startSec, const Grid& grid, const core::TempoMap& tempo) {
    const std::vector<engine::Onset> onsetsBefore = engine::detectOnsets(before, sampleRate);
    const std::vector<engine::Onset> onsetsAfter = engine::detectOnsets(after, sampleRate);
    return {
        .onsetsBefore = onsetsBefore.size(),
        .onsetsAfter = onsetsAfter.size(),
        .timingBeforeMs = meanAbsOffsetMs(onsetsBefore, sampleRate, startSec, grid, tempo),
        .timingAfterMs = meanAbsOffsetMs(onsetsAfter, sampleRate, startSec, grid, tempo),
        .pitchDriftCents = medianPitchDrift(onsetsBefore, onsetsAfter, sampleRate),
        .sharpnessChangeDb = meanAttackPeakOverBodyDb(after, onsetsAfter, sampleRate) -
                             meanAttackPeakOverBodyDb(before, onsetsBefore, sampleRate),
        .levelChangeDb = levelDb(meanSquare(after, 0, frames(after))) - levelDb(meanSquare(before, 0, frames(before)))};
}

}  // namespace emerick::app
