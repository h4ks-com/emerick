#include "emerick/app/warp_plan.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "emerick/model/clip_warp.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

using core::kMillisecondsPerSecond;

// A marker within this many seconds of an onset in the file stands for that onset.
constexpr double kSameSpotSeconds = 0.01;

struct Target {
    std::string id;
    double srcSec = 0.0;
    core::Ticks current = 0;
    core::Ticks wanted = 0;
};

std::vector<SegmentRatio> segmentRatios(const std::vector<Target>& kept, const std::vector<core::Ticks>& ticks,
                                        const core::TempoMap& tempo) {
    std::vector<SegmentRatio> ratios;
    for (std::size_t index = 1; index < kept.size(); ++index) {
        const double timeline = tempo.ticksToSeconds(ticks[index]) - tempo.ticksToSeconds(ticks[index - 1]);
        ratios.push_back({.from = kept[index - 1].id,
                          .to = kept[index].id,
                          .ratio = timeline / (kept[index].srcSec - kept[index - 1].srcSec)});
    }
    return ratios;
}

WarpPlan buildPlan(const model::AudioClip& clip, std::vector<Target> targets, const core::TempoMap& tempo) {
    for (const model::WarpMarker& marker : clip.warp) {
        if (std::ranges::none_of(targets, [&](const Target& target) {
                return std::abs(target.srcSec - marker.srcSec) < kSameSpotSeconds;
            })) {
            const core::Ticks at = clip.start + marker.tick;
            targets.push_back(
                {.id = "m" + onsetId(marker.srcSec).substr(1), .srcSec = marker.srcSec, .current = at, .wanted = at});
        }
    }
    std::ranges::sort(targets, {}, &Target::srcSec);
    WarpPlan plan;
    std::vector<Target> kept;
    std::vector<core::Ticks> ticks;
    for (const Target& target : targets) {
        const bool passes = !ticks.empty() && target.wanted <= ticks.back();
        const core::Ticks tick = passes ? target.current : target.wanted;
        if ((!ticks.empty() && tick <= ticks.back()) || (!kept.empty() && target.srcSec <= kept.back().srcSec)) {
            plan.warnings.push_back(target.id + " is dropped, since it would play at or before the one before it");
            continue;
        }
        if (passes) {
            plan.warnings.push_back(target.id + " stays put, since its move would pass the note before it");
        }
        kept.push_back(target);
        ticks.push_back(tick);
        plan.markers.push_back({.srcSec = target.srcSec, .tick = tick - clip.start});
        if (tick != target.current) {
            plan.moves.push_back({.id = target.id, .srcSec = target.srcSec, .from = target.current, .to = tick});
        }
    }
    plan.ratios = segmentRatios(kept, ticks, tempo);
    for (const SegmentRatio& segment : plan.ratios) {
        if (segment.ratio < kMinCleanRatio || segment.ratio > kMaxCleanRatio) {
            plan.warnings.push_back(
                std::format("{} to {} stretches by {:.2f}, outside {} to {}, which likely "
                            "smears; lower the strength or narrow the window",
                            segment.from, segment.to, segment.ratio, kMinCleanRatio, kMaxCleanRatio));
        }
    }
    return plan;
}

}  // namespace

std::string onsetId(double srcSec) { return std::format("o{}", std::llround(srcSec * kMillisecondsPerSecond)); }

std::vector<ClipOnset> clipOnsets(const model::AudioClip& clip, const AudioOnsets& analysis,
                                  const core::TempoMap& tempo, double sampleRate) {
    const double start = tempo.ticksToSeconds(clip.start);
    const double end = tempo.ticksToSeconds(clip.start + clip.length);
    std::vector<ClipOnset> result;
    for (const engine::Onset& onset : analysis.onsets) {
        const double srcSec = static_cast<double>(onset.frame) / analysis.sampleRate;
        const double timeline = model::timelineSeconds(clip, tempo, sampleRate, srcSec);
        if (timeline < start || timeline >= end) {
            continue;
        }
        result.push_back({.id = onsetId(srcSec),
                          .srcSec = srcSec,
                          .timelineSec = timeline,
                          .tick = tempo.secondsToTicks(timeline),
                          .strength = onset.strength,
                          .confidence = onset.confidence,
                          .pitchHz = onset.pitchHz});
    }
    return result;
}

double gridOffsetMs(double seconds, const Grid& grid, const core::TempoMap& tempo) {
    const core::Ticks line = model::quantized(tempo.secondsToTicks(seconds), grid.step, 1.0, grid.swing);
    return (seconds - tempo.ticksToSeconds(line)) * kMillisecondsPerSecond;
}

WarpPlan planQuantize(const model::AudioClip& clip, const std::vector<ClipOnset>& onsets, const core::TempoMap& tempo,
                      const QuantizeOptions& options) {
    const double strength = std::clamp(options.strength, 0.0, 1.0);
    return buildPlan(clip, onsets | std::views::transform([&](const ClipOnset& onset) {
                               const double offset = gridOffsetMs(onset.timelineSec, options.grid, tempo);
                               const bool moves = !options.windowMs || std::abs(offset) <= *options.windowMs;
                               const double wanted =
                                   onset.timelineSec - (moves ? strength * offset / kMillisecondsPerSecond : 0.0);
                               return Target{.id = onset.id,
                                             .srcSec = onset.srcSec,
                                             .current = onset.tick,
                                             .wanted = moves ? tempo.secondsToTicks(wanted) : onset.tick};
                           }) | std::ranges::to<std::vector>(),
                     tempo);
}

WarpPlan planAlign(const model::AudioClip& clip, const std::vector<ClipOnset>& onsets,
                   const std::vector<ClipOnset>& reference, const core::TempoMap& tempo, double windowMs) {
    return buildPlan(clip,
                     onsets | std::views::transform([&](const ClipOnset& onset) {
                         const auto nearest = std::ranges::min_element(reference, {}, [&](const ClipOnset& other) {
                             return std::abs(other.timelineSec - onset.timelineSec);
                         });
                         const bool matched =
                             nearest != reference.end() &&
                             std::abs(nearest->timelineSec - onset.timelineSec) * kMillisecondsPerSecond <= windowMs;
                         return Target{.id = onset.id,
                                       .srcSec = onset.srcSec,
                                       .current = onset.tick,
                                       .wanted = matched ? nearest->tick : onset.tick};
                     }) | std::ranges::to<std::vector>(),
                     tempo);
}

}  // namespace emerick::app
