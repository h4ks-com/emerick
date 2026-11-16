#include "emerick/drummer/render.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <random>
#include <span>
#include <utility>
#include <vector>

#include "dynamics.hpp"
#include "emerick/core/random.hpp"
#include "emerick/core/swing.hpp"
#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"

namespace emerick::drummer {

namespace {

constexpr std::uint32_t kHumanizeSeed = 0x9e3779b9;
constexpr double kMaxHumanizeTicks = 24.0;
constexpr double kMaxHumanizeVelocity = 16.0;

core::Ticks stretched(core::Ticks ticks, double stretch) {
    return static_cast<core::Ticks>(std::llround(static_cast<double>(ticks) * stretch));
}

// Adds the crash, and a kick when the bar has none, on the downbeat a fill lands on.
void landCrash(std::vector<Stroke>& strokes, double velocity, double stretch) {
    const auto onDownbeat = [&](KitPiece piece) {
        return std::ranges::any_of(strokes, [&](const Stroke& stroke) {
            return stroke.piece == piece && std::abs(stroke.offset) <= kSixteenth / 2;
        });
    };
    const bool crashed = onDownbeat(KitPiece::Crash) || onDownbeat(KitPiece::Crash2);
    const bool kicked = onDownbeat(KitPiece::Kick);
    if (!crashed) {
        strokes.push_back({.offset = 0, .piece = KitPiece::Crash, .velocity = velocity, .stretch = stretch});
    }
    if (!kicked) {
        strokes.push_back({.offset = 0, .piece = KitPiece::Kick, .velocity = velocity, .stretch = stretch});
    }
}

// A fill's first bar plays the groove it replaces, in the walk's feel, until the fill's first hit, so a fill that
// starts late keeps time before it.
std::vector<Stroke> strokesOf(const Library& library, Dynamics& dynamics, const PlayedBar& played, double feel,
                              double stretch) {
    const Pattern& pattern = library.patterns.at(played.pattern);
    std::vector<Stroke> strokes;
    dynamics.strike(strokes, played.pattern, played.barOfPattern, played.timeFrom, stretch);
    if (pattern.kind == PatternKind::Beat) {
        dynamics.gate(strokes, played.pattern, stretch);
    }
    if (played.groove && played.barOfPattern == 0) {
        const std::vector<Hit>& hits =
            library.bars.at(pattern.firstBar + static_cast<std::size_t>(played.barOfPattern)).hits;
        const core::Ticks firstHit =
            hits.empty() ? core::ticksPerBar(pattern.meter) : std::ranges::min(hits, {}, &Hit::offset).offset;
        const core::Ticks preludeEnd = firstHit - (kSixteenth / 2);
        const double end = static_cast<double>(preludeEnd) * stretch;
        std::vector<Stroke> prelude;
        dynamics.strike(prelude, *played.groove, played.grooveBar, played.grooveTimeFrom, feel);
        dynamics.gate(prelude, *played.groove, feel);
        std::ranges::copy_if(prelude, std::back_inserter(strokes),
                             [&](const Stroke& stroke) { return static_cast<double>(stroke.offset) * feel < end; });
    }
    return strokes;
}

}  // namespace

std::vector<DrumEvent> render(const Library& library, std::span<const PlayedBar> played, const Settings& settings,
                              core::Meter meter) {
    const core::Ticks length = core::ticksPerBar(meter);
    const double feel = barsPerWalkedBar(settings.feel);
    const double humanize = std::clamp(settings.humanize, 0.0, 1.0);
    std::mt19937 humanizer(settings.seed ^ kHumanizeSeed);
    Dynamics dynamics(library, settings);
    core::Ticks songEnd = 0;
    for (const PlayedBar& bar : played) {
        songEnd += stretched(length, bar.songTime ? 1.0 : feel);
    }
    std::vector<DrumEvent> events;
    core::Ticks slotStart = 0;
    for (const PlayedBar& bar : played) {
        const double stretch = bar.songTime ? 1.0 : feel;
        const core::Ticks slot = stretched(length, stretch);
        const core::Ticks sourceLength = core::ticksPerBar(library.patterns.at(bar.pattern).meter);
        const std::vector<Stroke> source = strokesOf(library, dynamics, bar, feel, stretch);
        for (core::Ticks repeat = 0; repeat < slot; repeat += stretched(sourceLength, stretch)) {
            std::vector<Stroke> strokes = source;
            if (bar.crashOnDownbeat && repeat == 0) {
                landCrash(strokes, dynamics.landing(), stretch);
            }
            for (const Stroke& stroke : strokes) {
                const double timing = core::randomSpread(humanizer);
                const double loudness = core::randomSpread(humanizer);
                const core::Ticks swung =
                    stroke.offset + core::swingOffset(sixteenthStep(stroke.offset), kSixteenth, settings.swing);
                const core::Ticks inSlot = repeat + stretched(swung, stroke.stretch);
                const PieceSetting& piece = settings.pieces.at(index(stroke.piece));
                const double velocity = softened(stroke.velocity) * std::max(0.0, piece.level);
                if (!piece.on || repeat + stretched(stroke.offset, stroke.stretch) >= slot ||
                    std::lround(velocity) < 1) {
                    continue;
                }
                const core::Ticks at = slotStart + inSlot + std::llround(timing * humanize * kMaxHumanizeTicks);
                if (at >= songEnd) {
                    continue;
                }
                events.push_back(
                    {.at = std::max<core::Ticks>(0, at),
                     .piece = stroke.piece,
                     .velocity = static_cast<std::uint8_t>(std::clamp(
                         static_cast<int>(std::lround(velocity + loudness * humanize * kMaxHumanizeVelocity)), 1,
                         kMaxVelocity))});
            }
        }
        slotStart += slot;
    }
    std::ranges::stable_sort(events, {}, [](const DrumEvent& event) { return std::pair{event.at, event.piece}; });
    return events;
}

}  // namespace emerick::drummer
