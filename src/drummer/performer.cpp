#include "emerick/drummer/performer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "emerick/core/random.hpp"
#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/render.hpp"
#include "fills.hpp"
#include "selection.hpp"

namespace emerick::drummer {

namespace {

constexpr double kLearnedTransition = 20.0;
constexpr std::size_t kPhraseBars = 4;
// A variation from the groove's recording must fit the settings this well, or the groove plays on unchanged.
constexpr double kMinFamilyFit = 0.05;

class RegionWalk {
public:
    RegionWalk(const Library& library, const Settings& settings, const Song& song, std::span<const Candidate> beats)
        : library_(&library), settings_(&settings), song_(&song), beats_(beats), random_(settings.seed) {}

    // The groove the region plays, then each phrase with a variation of it in its last slot.
    std::vector<PlayedBar> play() {
        const auto bars = static_cast<std::size_t>(std::max(0, song_->bars));
        std::vector<PlayedBar> played;
        base_ = pickBase(std::max<std::size_t>(1, bars));
        const Pattern& base = library_->patterns[base_];
        hand_ = base.rightHand;
        const auto length = static_cast<std::size_t>(base.bars);
        while (played.size() < bars) {
            const std::size_t phraseStart = played.size() / kPhraseBars * kPhraseBars;
            const std::size_t phraseEnd = phraseStart + kPhraseBars;
            const bool lastSlot = played.size() + length >= phraseEnd && phraseEnd <= bars;
            const std::size_t chosen = lastSlot ? pickVariation() : base_;
            const std::size_t take = std::min({length, bars - played.size(), phraseEnd - played.size()});
            for (std::size_t barOfPattern = 0; barOfPattern < take; ++barOfPattern) {
                played.push_back({.pattern = chosen,
                                  .barOfPattern = static_cast<int>(barOfPattern),
                                  .timeFrom = chosen == base_ ? std::nullopt : std::optional{base_}});
            }
        }
        return played;
    }

    [[nodiscard]] std::size_t groove() const { return base_; }

private:
    [[nodiscard]] double weight(const Candidate& candidate) const {
        const Pattern& pattern = library_->patterns[candidate.pattern];
        return candidate.styleWeight * closeness(pattern, settings_->complexity, settings_->loudness) *
               tempoFit(pattern, song_->bpm);
    }

    // A groove on the right hand asked for and short enough for the region, else one on that hand cut short, else one
    // that fits the region on another hand, else any.
    std::size_t pickBase(std::size_t bars) {
        const auto onHand = [&](const Pattern& pattern) {
            return !settings_->rightHand || pattern.rightHand == *settings_->rightHand;
        };
        const auto fitsRegion = [&](const Pattern& pattern) { return std::cmp_less_equal(pattern.bars, bars); };
        std::vector<Candidate> chosen;
        for (const auto& wanted : std::array<std::function<bool(const Pattern&)>, 3>{
                 [&](const Pattern& pattern) { return onHand(pattern) && fitsRegion(pattern); }, onHand, fitsRegion}) {
            chosen = beats_ | std::views::filter([&](const Candidate& candidate) {
                         return wanted(library_->patterns[candidate.pattern]);
                     }) |
                     std::ranges::to<std::vector>();
            if (!chosen.empty()) {
                break;
            }
        }
        if (chosen.empty()) {
            chosen.assign(beats_.begin(), beats_.end());
        }
        const auto weights = chosen |
                             std::views::transform([&](const Candidate& candidate) { return weight(candidate); }) |
                             std::ranges::to<std::vector>();
        return chosen[pickAt(weights, core::randomUnit(random_))].pattern;
    }

    // Another pattern of the groove's length from the same recording, on the same right hand, favoring the one the
    // drummer played after the groove; the groove itself when none fits.
    std::size_t pickVariation() {
        const Pattern& base = library_->patterns[base_];
        std::vector<std::size_t> patterns;
        std::vector<double> weights;
        for (const Candidate& candidate : beats_) {
            const Pattern& pattern = library_->patterns[candidate.pattern];
            if (candidate.pattern == base_ || pattern.family != base.family || pattern.bars != base.bars ||
                pattern.rightHand != hand_ ||
                closeness(pattern, settings_->complexity, settings_->loudness) < kMinFamilyFit) {
                continue;
            }
            patterns.push_back(candidate.pattern);
            weights.push_back(weight(candidate) * (base.next == candidate.pattern ? kLearnedTransition : 1.0));
        }
        const double unit = core::randomUnit(random_);
        return patterns.empty() ? base_ : patterns[pickAt(weights, unit)];
    }

    const Library* library_;
    const Settings* settings_;
    const Song* song_;
    std::span<const Candidate> beats_;
    std::mt19937 random_;
    std::size_t base_ = 0;
    RightHand hand_ = RightHand::Other;
};

void layFills(Performance& performance, const Library& library, const std::vector<std::optional<std::size_t>>& fillAt) {
    const std::size_t bars = performance.bars.size();
    for (std::size_t bar = 0; bar < bars; ++bar) {
        if (const std::optional<std::size_t> fill = fillAt[bar]) {
            const auto length = std::min(bars - bar, static_cast<std::size_t>(library.patterns[*fill].bars));
            for (std::size_t barOfPattern = 0; barOfPattern < length; ++barOfPattern) {
                PlayedBar& played = performance.bars[bar + barOfPattern];
                played = {.pattern = *fill,
                          .barOfPattern = static_cast<int>(barOfPattern),
                          .crashOnDownbeat = false,
                          .groove = played.pattern,
                          .grooveBar = played.barOfPattern,
                          .grooveTimeFrom = played.timeFrom};
            }
        }
    }
}

// Drummers land a fill on a crash, so the bar after one, and a region right after another, starts with a crash and a
// kick.
void landCrashes(Performance& performance, const Library& library, const Song& song) {
    const auto isFill = [&](const PlayedBar& bar) { return library.patterns[bar.pattern].kind == PatternKind::Fill; };
    for (std::size_t bar = 0; bar < performance.bars.size(); ++bar) {
        const bool afterFill = bar == 0 ? song.afterRegion : isFill(performance.bars[bar - 1]);
        performance.bars[bar].crashOnDownbeat = afterFill && !isFill(performance.bars[bar]);
    }
}

bool backbeatInEveryBar(const Library& library, const Pattern& pattern) {
    const auto onBeat = [](const Hit& hit, core::Ticks beat) {
        return (hit.piece == KitPiece::Snare || hit.piece == KitPiece::SnareRim || hit.piece == KitPiece::SideStick) &&
               std::abs(hit.offset - beat) <= kSixteenth / 2;
    };
    for (int bar = 0; bar < pattern.bars; ++bar) {
        const std::vector<Hit>& hits = library.bars[pattern.firstBar + static_cast<std::size_t>(bar)].hits;
        for (const core::Ticks beat : {core::kTicksPerQuarter, 3 * core::kTicksPerQuarter}) {
            if (std::ranges::none_of(hits, [&](const Hit& hit) { return onBeat(hit, beat); })) {
                return false;
            }
        }
    }
    return true;
}

bool groundedInEveryBar(const Library& library, const Pattern& pattern) {
    const auto grounds = [](const Hit& hit) {
        return !keepsTime(hit.piece) && hit.piece != KitPiece::SnareGhost && hit.piece != KitPiece::Crash &&
               hit.piece != KitPiece::Crash2;
    };
    for (int bar = 0; bar < pattern.bars; ++bar) {
        const std::vector<Hit>& hits = library.bars[pattern.firstBar + static_cast<std::size_t>(bar)].hits;
        if (std::ranges::none_of(hits, grounds)) {
            return false;
        }
    }
    return true;
}

std::vector<Candidate> keptWhere(std::vector<Candidate> beats, const auto& keeps) {
    std::vector<Candidate> kept =
        beats | std::views::filter([&](const Candidate& candidate) { return keeps(candidate.pattern); }) |
        std::ranges::to<std::vector>();
    return kept.empty() ? beats : kept;
}

// Grooves with a drum under the cymbals in every bar, since a bar of ride alone sounds empty, and in a backbeat style
// in 4/4 with the snare on 2 and 4 in every bar, each when the style has any.
std::vector<Candidate> groovesFor(const Library& library, Style style, core::Meter meter) {
    std::vector<Candidate> beats =
        keptWhere(candidatesFor(library, PatternKind::Beat, style, meter),
                  [&](std::size_t pattern) { return groundedInEveryBar(library, library.patterns[pattern]); });
    if (!playsBackbeat(style) || meter != core::Meter{}) {
        return beats;
    }
    return keptWhere(std::move(beats),
                     [&](std::size_t pattern) { return backbeatInEveryBar(library, library.patterns[pattern]); });
}

bool endsInSongTime(const Song& song, TimeFeel feel) {
    return feel == TimeFeel::Half && song.fillIntoNext && song.bars % 2 == 1;
}

Song walkedSong(const Song& song, TimeFeel feel) {
    Song walked = song;
    if (endsInSongTime(song, feel)) {
        walked.bars = song.bars / 2;
        walked.bpm = song.bpm / 2.0;
        walked.fillIntoNext = false;
    } else if (feel == TimeFeel::Half) {
        walked.bars = (song.bars + 1) / 2;
        walked.bpm = song.bpm / 2.0;
    } else if (feel == TimeFeel::Double) {
        walked.bars = song.bars * 2;
        walked.bpm = song.bpm * 2.0;
    }
    return walked;
}

// The last bar of an odd half-time region: a fill at the song's tempo over the groove bar the walk would play next, or
// that groove bar when no fill fits.
PlayedBar songTimeFill(const Library& library, std::span<const Candidate> fills, const Settings& settings,
                       const Song& song, std::size_t groove, std::size_t walkedBars) {
    const int grooveBar = static_cast<int>(walkedBars % static_cast<std::size_t>(library.patterns[groove].bars));
    const Song lastBar{.bars = 1, .meter = song.meter, .bpm = song.bpm, .fillIntoNext = true};
    const std::optional<std::size_t> fill =
        placeFills(library, fills, settings, lastBar, library.patterns[groove]).front();
    if (!fill) {
        return {.pattern = groove, .barOfPattern = grooveBar};
    }
    return {.pattern = *fill, .groove = groove, .grooveBar = grooveBar, .songTime = true};
}

}  // namespace

double barsPerWalkedBar(TimeFeel feel) {
    switch (feel) {
        case TimeFeel::Half:
            return 2.0;
        case TimeFeel::Double:
            return 0.5;
        case TimeFeel::Normal:
            break;
    }
    return 1.0;
}

Performance perform(const Library& library, const Settings& settings, const Song& song) {
    const std::vector<Candidate> beats = groovesFor(library, settings.style, song.meter);
    if (beats.empty()) {
        throw LibraryError("The drum library has no beats to play.");
    }
    const std::vector<Candidate> fills = candidatesFor(library, PatternKind::Fill, settings.style, song.meter);
    const Song walked = walkedSong(song, settings.feel);
    RegionWalk walk(library, settings, walked, beats);
    Performance performance;
    performance.bars = walk.play();
    const Pattern& groove = library.patterns[walk.groove()];
    if (!performance.bars.empty()) {
        layFills(performance, library, placeFills(library, fills, settings, walked, groove));
    }
    if (endsInSongTime(song, settings.feel)) {
        performance.bars.push_back(
            songTimeFill(library, fills, settings, song, walk.groove(), performance.bars.size()));
    }
    landCrashes(performance, library, walked);
    performance.events = render(library, performance.bars, settings, song.meter);
    return performance;
}

}  // namespace emerick::drummer
