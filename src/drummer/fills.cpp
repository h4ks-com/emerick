#include "fills.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <vector>

#include "emerick/core/random.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"
#include "selection.hpp"

namespace emerick::drummer {

namespace {

constexpr std::uint32_t kFillSeed = 0x85ebca6b;
constexpr double kPhraseFillChance = 0.5;
constexpr std::size_t kPhraseBars = 4;
// A fill from the session the groove's drummer played in fits it this many times better than another.
constexpr double kSameSessionFill = 8.0;

// The longest fills that fit the room, so a shorter one plays at the room's end after the groove.
std::optional<std::size_t> pickFill(const Library& library, std::span<const Candidate> fills, const Settings& settings,
                                    const Song& song, const Pattern& groove, int room, double unit) {
    const auto fits = [&](const Candidate& candidate) { return library.patterns[candidate.pattern].bars <= room; };
    int longest = 0;
    for (const Candidate& candidate : fills | std::views::filter(fits)) {
        longest = std::max(longest, library.patterns[candidate.pattern].bars);
    }
    const auto fitting = fills | std::views::filter([&](const Candidate& candidate) {
                             return library.patterns[candidate.pattern].bars == longest;
                         }) |
                         std::ranges::to<std::vector>();
    if (fitting.empty()) {
        return std::nullopt;
    }
    const double intensity = (settings.complexity + settings.fillAmount) / 2.0;
    const auto weights = fitting | std::views::transform([&](const Candidate& candidate) {
                             const Pattern& fill = library.patterns[candidate.pattern];
                             return candidate.styleWeight * closeness(fill, intensity, settings.loudness) *
                                    tempoFit(fill, song.bpm) *
                                    (fill.session == groove.session ? kSameSessionFill : 1.0);
                         }) |
                         std::ranges::to<std::vector>();
    return fitting[pickAt(weights, unit)].pattern;
}

}  // namespace

std::vector<std::optional<std::size_t>> placeFills(const Library& library, std::span<const Candidate> fills,
                                                   const Settings& settings, const Song& song, const Pattern& groove) {
    const auto bars = static_cast<std::size_t>(std::max(0, song.bars));
    const std::size_t endRoom =
        song.fillIntoNext ? std::min(bars, static_cast<std::size_t>(std::max(1, settings.fillBars))) : 0;
    std::vector<std::optional<std::size_t>> fillAt(bars);
    const auto place = [&](std::size_t first, std::size_t room, double unit) {
        if (const std::optional<std::size_t> fill =
                pickFill(library, fills, settings, song, groove, static_cast<int>(room), unit)) {
            fillAt[first + room - static_cast<std::size_t>(library.patterns[*fill].bars)] = fill;
        }
    };
    std::mt19937 random(settings.seed ^ kFillSeed);
    for (std::size_t bar = 0; bar < bars; ++bar) {
        if (endRoom > 0 && bar == bars - endRoom) {
            place(bar, endRoom, core::randomUnit(random));
        }
        if (bar % kPhraseBars != kPhraseBars - 1) {
            continue;
        }
        const double roll = core::randomUnit(random);
        const double unit = core::randomUnit(random);
        if (roll < settings.fillAmount * kPhraseFillChance && bar + 1 + endRoom < bars) {
            place(bar, 1, unit);
        }
    }
    return fillAt;
}

}  // namespace emerick::drummer
