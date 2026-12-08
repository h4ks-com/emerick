#include "emerick/drummer/performer.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "shipped_library.hpp"

using namespace emerick::drummer;
using emerick::core::Meter;
using emerick::core::Ticks;

namespace {

constexpr Ticks kBar = 3840;

Song plainSong(int bars) { return {.bars = bars}; }

const Pattern& patternOf(const PlayedBar& bar) { return shippedLibrary().patterns.at(bar.pattern); }

bool isFill(const PlayedBar& bar) { return patternOf(bar).kind == PatternKind::Fill; }

auto beatBars(const Performance& performance) {
    return performance.bars | std::views::filter([](const PlayedBar& bar) { return !isFill(bar); });
}

double meanScore(const Performance& performance, double Pattern::* score) {
    double sum = 0.0;
    int beats = 0;
    for (const PlayedBar& bar : beatBars(performance)) {
        sum += patternOf(bar).*score;
        ++beats;
    }
    return sum / beats;
}

double meanScoreOver(double Settings::* knob, double Pattern::* score, double value) {
    double sum = 0.0;
    constexpr int kSeeds = 12;
    for (std::uint32_t seed = 1; seed <= kSeeds; ++seed) {
        Settings settings{.seed = seed};
        settings.*knob = value;
        sum += meanScore(perform(shippedLibrary(), settings, plainSong(8)), score);
    }
    return sum / kSeeds;
}

std::vector<bool> fillBars(const Performance& performance) {
    return performance.bars | std::views::transform(isFill) | std::ranges::to<std::vector>();
}

// A library holding one 2-bar beat of kicks on every beat.
Library twoBarLibrary() {
    Library library;
    for (int bar = 0; bar < 2; ++bar) {
        Bar played;
        for (Ticks beat = 0; beat < 4; ++beat) {
            played.hits.push_back(
                {.offset = beat * emerick::core::kTicksPerQuarter, .piece = KitPiece::Kick, .velocity = 100});
        }
        library.bars.push_back(played);
    }
    library.patterns.push_back({.kind = PatternKind::Beat, .firstBar = 0, .bars = 2});
    return library;
}

Ticks longestSilence(const Performance& performance, Ticks songEnd) {
    Ticks longest = 0;
    Ticks last = 0;
    for (const DrumEvent& event : performance.events) {
        longest = std::max(longest, event.at - last);
        last = event.at;
    }
    return std::max(longest, songEnd - last);
}

// Hats, ride or crash on more than half the beats, as a groove keeps time.
bool keepsTime(const Bar& bar, Meter meter) {
    const Ticks beat = emerick::core::kTicksPerQuarter * 4 / meter.denominator;
    const Ticks beats = emerick::core::ticksPerBar(meter) / beat;
    std::vector<bool> kept(static_cast<std::size_t>(beats), false);
    for (const Hit& hit : bar.hits) {
        const bool timekeeper = hit.piece == KitPiece::HiHatClosed || hit.piece == KitPiece::HiHatOpen ||
                                hit.piece == KitPiece::Ride || hit.piece == KitPiece::RideBell ||
                                hit.piece == KitPiece::Crash || hit.piece == KitPiece::Crash2;
        const Ticks at = (hit.offset + (kSixteenth / 2)) / beat;
        if (timekeeper && at >= 0 && at < beats) {
            kept.at(static_cast<std::size_t>(at)) = true;
        }
    }
    return 2 * std::ranges::count(kept, true) > beats;
}

constexpr int kSeeds = 8;

// The sound power of the bars on a General MIDI player, whose level grows with the square of the velocity.
double energyDb(Style style, double loudness) {
    double sum = 0.0;
    for (std::uint32_t seed = 1; seed <= kSeeds; ++seed) {
        const Performance performance = perform(
            shippedLibrary(), {.style = style, .loudness = loudness, .fillAmount = 0.0, .seed = seed}, plainSong(8));
        for (const DrumEvent& event : performance.events) {
            sum += std::pow(event.velocity / 127.0, 4.0);
        }
    }
    return 10.0 * std::log10(sum / (8.0 * kSeeds));
}

// A hit up to half a 16th early belongs to the bar it leads into.
std::size_t barOf(const DrumEvent& event) { return static_cast<std::size_t>((event.at + (kSixteenth / 2)) / kBar); }

double hitsPerBeatBar(Style style, double complexity) {
    std::size_t hits = 0;
    std::size_t bars = 0;
    for (std::uint32_t seed = 1; seed <= kSeeds; ++seed) {
        const Performance performance =
            perform(shippedLibrary(), {.style = style, .complexity = complexity, .fillAmount = 0.0, .seed = seed},
                    plainSong(8));
        for (std::size_t bar = 0; bar < performance.bars.size(); ++bar) {
            if (!isFill(performance.bars[bar])) {
                ++bars;
                hits += static_cast<std::size_t>(std::ranges::count_if(
                    performance.events, [&](const DrumEvent& event) { return barOf(event) == bar; }));
            }
        }
    }
    return static_cast<double>(hits) / static_cast<double>(bars);
}

bool snareNear(const Performance& performance, Ticks at) {
    return std::ranges::any_of(performance.events, [&](const DrumEvent& event) {
        return (event.piece == KitPiece::Snare || event.piece == KitPiece::SnareRim ||
                event.piece == KitPiece::SideStick) &&
               std::abs(event.at - at) <= kSixteenth / 2;
    });
}

std::vector<DrumEvent> timeKeepingIn(const Performance& performance, std::size_t bar) {
    const Ticks start = static_cast<Ticks>(bar) * kBar;
    std::vector<DrumEvent> kept;
    for (const DrumEvent& event : performance.events) {
        if (keepsTime(event.piece) && barOf(event) == bar) {
            kept.push_back({.at = event.at - start, .piece = event.piece, .velocity = event.velocity});
        }
    }
    return kept;
}

double meanBeatBpm(const Performance& performance) {
    double sum = 0.0;
    int beats = 0;
    for (const PlayedBar& bar : beatBars(performance)) {
        sum += patternOf(bar).bpm;
        ++beats;
    }
    return sum / beats;
}

}  // namespace

TEST_CASE("every style grows about 7 dB louder from loudness 0.25 to 0.75, and styles play near one level") {
    double quietest = 1000.0;
    double loudest = -1000.0;
    for (std::size_t at = 0; at < kStyleCount; ++at) {
        const auto style = static_cast<Style>(at);
        CAPTURE(kStyleNames.at(at));
        double previous = -1000.0;
        for (const double loudness : {0.1, 0.25, 0.5, 0.75, 0.9}) {
            const double energy = energyDb(style, loudness);
            CAPTURE(loudness, energy);
            CHECK(energy > previous);
            previous = energy;
        }
        const double step = energyDb(style, 0.75) - energyDb(style, 0.25);
        CAPTURE(step);
        CHECK(step >= 5.5);
        CHECK(step <= 9.0);
        const double middle = energyDb(style, 0.5);
        quietest = std::min(quietest, middle);
        loudest = std::max(loudest, middle);
    }
    CAPTURE(quietest, loudest);
    CHECK(loudest - quietest <= 5.0);
}

TEST_CASE("every style plays at most 0.6 times the hits at complexity 0.1 that it plays at 0.9") {
    for (std::size_t at = 0; at < kStyleCount; ++at) {
        const auto style = static_cast<Style>(at);
        const double sparse = hitsPerBeatBar(style, 0.1);
        const double busy = hitsPerBeatBar(style, 0.9);
        CAPTURE(kStyleNames.at(at), sparse, busy);
        CHECK(sparse <= 0.6 * busy);
    }
}

TEST_CASE("backbeat styles keep the snare on 2 and 4") {
    for (const Style style : {Style::Rock, Style::Pop, Style::Hiphop}) {
        int held = 0;
        int beats = 0;
        for (std::uint32_t seed = 1; seed <= 20; ++seed) {
            const Performance performance = perform(shippedLibrary(), {.style = style, .seed = seed}, plainSong(8));
            for (std::size_t bar = 0; bar < performance.bars.size(); ++bar) {
                if (isFill(performance.bars[bar])) {
                    continue;
                }
                const Ticks start = static_cast<Ticks>(bar) * kBar;
                ++beats;
                held += snareNear(performance, start + 960) && snareNear(performance, start + 2880) ? 1 : 0;
            }
        }
        CAPTURE(kStyleNames.at(index(style)), held, beats);
        CHECK(held * 100 >= beats * 85);
    }
}

TEST_CASE("a variation plays over the groove's own hats or ride") {
    int varied = 0;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        CAPTURE(seed);
        const Performance performance = perform(shippedLibrary(), {.fillAmount = 0.0, .seed = seed}, plainSong(8));
        const auto length = static_cast<std::size_t>(patternOf(performance.bars.front()).bars);
        for (std::size_t bar = 1; bar < performance.bars.size(); ++bar) {
            // We compare with the groove at the start of the second phrase, since bar 0 moves an early downbeat to 0.
            const std::size_t groove = 4 + (bar % length);
            CAPTURE(bar);
            varied += performance.bars[bar].pattern != performance.bars[groove].pattern ? 1 : 0;
            CHECK(timeKeepingIn(performance, bar) == timeKeepingIn(performance, groove));
        }
    }
    CHECK(varied > 0);
}

TEST_CASE("half time plays grooves from near half the tempo over two bars, double time from near twice in one") {
    double normalBpm = 0.0;
    double halfBpm = 0.0;
    double doubleBpm = 0.0;
    int halfBackbeats = 0;
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        const Performance normal = perform(shippedLibrary(), {.fillAmount = 0.0, .seed = seed}, plainSong(8));
        const Performance half =
            perform(shippedLibrary(), {.fillAmount = 0.0, .feel = TimeFeel::Half, .seed = seed}, plainSong(8));
        const Performance twice =
            perform(shippedLibrary(), {.fillAmount = 0.0, .feel = TimeFeel::Double, .seed = seed}, plainSong(8));
        REQUIRE(half.bars.size() == 4);
        REQUIRE(twice.bars.size() == 16);
        CHECK(half.events.back().at < 8 * kBar);
        CHECK(twice.events.back().at < 8 * kBar);
        normalBpm += meanBeatBpm(normal);
        halfBpm += meanBeatBpm(half);
        doubleBpm += meanBeatBpm(twice);
        for (Ticks bar = 0; bar < 8; ++bar) {
            halfBackbeats += snareNear(half, (bar * kBar) + (kBar / 2)) ? 1 : 0;
        }
    }
    CAPTURE(normalBpm / 12, halfBpm / 12, doubleBpm / 12);
    CHECK(halfBpm < normalBpm * 0.75);
    CHECK(doubleBpm > normalBpm * 1.1);
    CHECK(halfBackbeats * 100 >= 12 * 8 * 85);
}

TEST_CASE("the same seed plays the same performance and another seed another") {
    const Song song{.bars = 16, .fillIntoNext = true};
    const Performance first = perform(shippedLibrary(), {.seed = 7}, song);
    const Performance again = perform(shippedLibrary(), {.seed = 7}, song);
    const Performance other = perform(shippedLibrary(), {.seed = 8}, song);
    CHECK(first.events == again.events);
    CHECK(first.events != other.events);
    CHECK(first.bars.size() == 16);
}

TEST_CASE("more complexity plays more complex patterns") {
    double previous = -1.0;
    for (const double complexity : {0.1, 0.3, 0.5, 0.7, 0.9}) {
        const double played = meanScoreOver(&Settings::complexity, &Pattern::complexity, complexity);
        CAPTURE(complexity, played);
        CHECK(played > previous);
        previous = played;
    }
}

TEST_CASE("more loudness leans toward patterns played louder") {
    CHECK(meanScoreOver(&Settings::loudness, &Pattern::loudness, 0.9) >
          meanScoreOver(&Settings::loudness, &Pattern::loudness, 0.1));
}

TEST_CASE("a region plays one drummer's groove on one right hand, with a variation at the end of each phrase") {
    int varied = 0;
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        CAPTURE(seed);
        const Performance performance = perform(shippedLibrary(), {.fillAmount = 0.0, .seed = seed}, plainSong(16));
        const Pattern& groove = patternOf(performance.bars.front());
        for (const PlayedBar& bar : beatBars(performance)) {
            CHECK(patternOf(bar).family == groove.family);
            CHECK(patternOf(bar).rightHand == groove.rightHand);
        }
        if (groove.bars == 1) {
            for (const std::size_t bar : {1U, 2U, 5U, 9U}) {
                CHECK(performance.bars.at(bar).pattern == performance.bars.front().pattern);
            }
        }
        for (std::size_t bar = 0; bar < performance.bars.size(); ++bar) {
            const bool phraseEnd = bar % 4 + static_cast<std::size_t>(groove.bars) >= 4;
            varied += phraseEnd && performance.bars[bar].pattern != performance.bars.front().pattern ? 1 : 0;
        }
    }
    CHECK(varied > 0);
}

TEST_CASE("a region keeps time on the right hand asked for") {
    for (const RightHand hand : {RightHand::Hats, RightHand::Ride}) {
        for (std::uint32_t seed = 1; seed <= 5; ++seed) {
            const Performance performance = perform(shippedLibrary(), {.rightHand = hand, .seed = seed}, plainSong(8));
            for (const PlayedBar& bar : beatBars(performance)) {
                CHECK(patternOf(bar).rightHand == hand);
            }
        }
    }
}

TEST_CASE("the drummer picks grooves played near the song's tempo") {
    const auto gap = [](double bpm) {
        double sum = 0.0;
        for (std::uint32_t seed = 1; seed <= 12; ++seed) {
            const Performance performance =
                perform(shippedLibrary(), {.style = Style::Jazz, .seed = seed}, {.bars = 4, .bpm = bpm});
            sum += std::abs(patternOf(performance.bars.front()).bpm - bpm);
        }
        return sum / 12.0;
    };
    CHECK(gap(180.0) < 25.0);
    CHECK(gap(100.0) < 25.0);
}

TEST_CASE("fills come from the session the groove's drummer played in when it has one") {
    int same = 0;
    int fills = 0;
    for (std::uint32_t seed = 1; seed <= 40; ++seed) {
        const Performance performance =
            perform(shippedLibrary(), {.style = Style::Pop, .fillAmount = 1.0, .seed = seed},
                    {.bars = 8, .fillIntoNext = true});
        const Pattern& groove = patternOf(performance.bars.front());
        for (const PlayedBar& bar : performance.bars) {
            if (isFill(bar)) {
                ++fills;
                same += patternOf(bar).session == groove.session ? 1 : 0;
            }
        }
    }
    REQUIRE(fills > 0);
    CHECK(same * 5 > fills * 2);
}

TEST_CASE("with no fill amount, a fill lands only in the bars before the next region") {
    for (const int length : {1, 2}) {
        const Performance performance = perform(shippedLibrary(), {.fillAmount = 0.0, .fillBars = length, .seed = 3},
                                                {.bars = 8, .fillIntoNext = true});
        std::vector<bool> expected(8, false);
        for (int bar = 8 - length; bar < 8; ++bar) {
            expected.at(static_cast<std::size_t>(bar)) = true;
        }
        CAPTURE(length);
        CHECK(fillBars(performance) == expected);
    }
    const Performance last = perform(shippedLibrary(), {.fillAmount = 0.0, .seed = 3}, plainSong(8));
    CHECK(std::ranges::count(fillBars(last), true) == 0);
}

TEST_CASE("a full fill amount adds fills at the ends of phrases") {
    const Performance performance = perform(shippedLibrary(), {.fillAmount = 1.0, .seed = 5}, plainSong(32));
    CHECK(std::ranges::count(fillBars(performance), true) > 0);
}

TEST_CASE("every bar after a fill, and a region after another, starts with a crash and a kick") {
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        const Performance performance =
            perform(shippedLibrary(), {.fillAmount = 1.0, .seed = seed}, {.bars = 16, .afterRegion = true});
        CHECK(performance.bars.front().crashOnDownbeat);
        for (std::size_t bar = 1; bar < performance.bars.size(); ++bar) {
            CAPTURE(seed, bar);
            CHECK(performance.bars[bar].crashOnDownbeat ==
                  (isFill(performance.bars[bar - 1]) && !isFill(performance.bars[bar])));
            if (performance.bars[bar].crashOnDownbeat) {
                const Ticks downbeat = static_cast<Ticks>(bar) * kBar;
                const auto at = [&](KitPiece piece) {
                    return std::ranges::any_of(performance.events, [&](const DrumEvent& event) {
                        return event.piece == piece && std::abs(event.at - downbeat) <= kSixteenth / 2;
                    });
                };
                CHECK((at(KitPiece::Crash) || at(KitPiece::Crash2)));
                CHECK(at(KitPiece::Kick));
            }
        }
    }
}

TEST_CASE("every style plays in every meter, styles with few patterns borrowing from the nearest") {
    for (std::size_t style = 0; style < kStyleCount; ++style) {
        for (const Meter meter : {Meter{}, Meter{3, 4}, Meter{7, 8}, Meter{12, 8}, Meter{7, 4}}) {
            CAPTURE(kStyleNames.at(style), meter.numerator, meter.denominator);
            const Performance performance =
                perform(shippedLibrary(), {.style = static_cast<Style>(style)}, {.bars = 4, .meter = meter});
            const Ticks songEnd = 4 * emerick::core::ticksPerBar(meter);
            REQUIRE_FALSE(performance.events.empty());
            CHECK(performance.events.back().at < songEnd);
            CHECK(longestSilence(performance, songEnd) <= (2 * emerick::core::kTicksPerQuarter) + kSixteenth);
        }
    }
}

TEST_CASE("in every style the beats the drummer plays keep time") {
    const Library& library = shippedLibrary();
    for (std::size_t style = 0; style < kStyleCount; ++style) {
        CAPTURE(kStyleNames.at(style));
        const Performance performance = perform(library, {.style = static_cast<Style>(style), .seed = 3},
                                                {.bars = 16, .fillIntoNext = true, .afterRegion = true});
        CHECK_FALSE(isFill(performance.bars.front()));
        for (const PlayedBar& bar : beatBars(performance)) {
            const Pattern& pattern = patternOf(bar);
            CHECK(keepsTime(library.bars.at(pattern.firstBar + static_cast<std::size_t>(bar.barOfPattern)),
                            pattern.meter));
        }
    }
}

TEST_CASE("humanize moves hits a little and keeps the seed's choice of patterns") {
    const Song song = plainSong(8);
    const Performance tight = perform(shippedLibrary(), {.seed = 2}, song);
    const Performance loose = perform(shippedLibrary(), {.humanize = 1.0, .seed = 2}, song);
    CHECK(std::ranges::equal(tight.bars, loose.bars, {}, &PlayedBar::pattern, &PlayedBar::pattern));
    CHECK(tight.events != loose.events);
    REQUIRE(tight.events.size() == loose.events.size());
}

TEST_CASE("a longer region keeps the bars of a shorter one before its last phrase") {
    for (const double fillAmount : {0.0, 1.0}) {
        const Settings settings{.fillAmount = fillAmount, .seed = 9};
        const Performance shorter = perform(shippedLibrary(), settings, plainSong(16));
        const Performance longer = perform(shippedLibrary(), settings, plainSong(24));
        CAPTURE(fillAmount);
        CHECK(std::ranges::equal(std::span{shorter.bars}.first(12), std::span{longer.bars}.first(12), {},
                                 &PlayedBar::pattern, &PlayedBar::pattern));
    }
}

TEST_CASE("the fill amount changes only the bars that hold fills or follow them") {
    const Song song{.bars = 32, .fillIntoNext = true};
    const Performance few = perform(shippedLibrary(), {.fillAmount = 0.0, .seed = 6}, song);
    const Performance many = perform(shippedLibrary(), {.fillAmount = 1.0, .seed = 6}, song);
    const std::vector<bool> fewFills = fillBars(few);
    const std::vector<bool> manyFills = fillBars(many);
    REQUIRE(std::ranges::count(manyFills, true) > std::ranges::count(fewFills, true));
    for (std::size_t bar = 0; bar < few.bars.size(); ++bar) {
        if (!fewFills[bar] && !manyFills[bar]) {
            CAPTURE(bar);
            CHECK(few.bars[bar].pattern == many.bars[bar].pattern);
            CHECK(few.bars[bar].barOfPattern == many.bars[bar].barOfPattern);
        }
    }
}

TEST_CASE("a groove longer than the region plays cut short") {
    const Library library = twoBarLibrary();
    const Performance performance = perform(library, {}, {.bars = 1});
    REQUIRE(performance.bars.size() == 1);
    CHECK(performance.bars[0].barOfPattern == 0);
    CHECK(library.patterns.at(performance.bars[0].pattern).bars == 2);
    CHECK(performance.events.size() == 4);
}

TEST_CASE("a region locked to a right hand plays a longer groove on it cut short before another hand") {
    Library library = twoBarLibrary();
    library.patterns.front().rightHand = RightHand::Ride;
    library.bars.push_back({{{.offset = 0, .piece = KitPiece::HiHatClosed, .velocity = 80}}});
    library.patterns.push_back({.kind = PatternKind::Beat, .firstBar = 2, .bars = 1, .rightHand = RightHand::Hats});
    for (std::uint32_t seed = 1; seed <= 8; ++seed) {
        const Performance performance = perform(library, {.rightHand = RightHand::Ride, .seed = seed}, {.bars = 1});
        CHECK(library.patterns.at(performance.bars.front().pattern).rightHand == RightHand::Ride);
    }
}

TEST_CASE("strong hits grow louder up to full loudness and no hit reaches the top of the range") {
    const auto velocities = [](Style style, double loudness) {
        std::vector<int> played;
        for (std::uint32_t seed = 1; seed <= 4; ++seed) {
            const Performance performance =
                perform(shippedLibrary(), {.style = style, .loudness = loudness, .seed = seed}, plainSong(8));
            for (const DrumEvent& event : performance.events) {
                played.push_back(event.velocity);
            }
        }
        std::ranges::sort(played);
        return played;
    };
    const auto strong = [](const std::vector<int>& played) { return played.at(played.size() * 9 / 10); };
    for (std::size_t at = 0; at < kStyleCount; ++at) {
        const auto style = static_cast<Style>(at);
        const std::vector<int> nearlyFull = velocities(style, 0.85);
        const std::vector<int> full = velocities(style, 1.0);
        CAPTURE(kStyleNames.at(at), strong(nearlyFull), strong(full), full.back());
        CHECK(full.back() < kMaxVelocity);
        CHECK(strong(nearlyFull) < strong(full));
    }
}

TEST_CASE("an odd half-time region ends with its whole fill into the next region") {
    for (const int bars : {1, 5}) {
        for (std::uint32_t seed = 1; seed <= 6; ++seed) {
            CAPTURE(bars, seed);
            const Performance performance =
                perform(shippedLibrary(), {.feel = TimeFeel::Half, .seed = seed}, {.bars = bars, .fillIntoNext = true});
            const Ticks end = bars * kBar;
            REQUIRE(isFill(performance.bars.back()));
            CHECK(performance.events.back().at < end);
            CHECK(performance.events.back().at >= end - (emerick::core::kTicksPerQuarter / 2));
        }
    }
}

namespace {

// A rock groove with a snare on the given ticks and hats on the 8ths.
std::size_t addGroove(Library& library, Meter meter, std::initializer_list<Ticks> snares) {
    Bar bar;
    for (Ticks at = 0; at < emerick::core::ticksPerBar(meter); at += 480) {
        bar.hits.push_back({.offset = at, .piece = KitPiece::HiHatClosed, .velocity = 80});
    }
    for (const Ticks at : snares) {
        bar.hits.push_back({.offset = at, .piece = KitPiece::Snare, .velocity = 100});
    }
    library.patterns.push_back({.kind = PatternKind::Beat, .meter = meter, .firstBar = library.bars.size(), .bars = 1});
    library.bars.push_back(bar);
    return library.patterns.size() - 1;
}

std::set<std::size_t> groovesPlayed(const Library& library, Meter meter) {
    std::set<std::size_t> played;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        played.insert(perform(library, {.seed = seed}, {.bars = 1, .meter = meter}).bars.front().pattern);
    }
    return played;
}

}  // namespace

TEST_CASE("a backbeat style in 4/4 plays only grooves with a backbeat, when it has any") {
    Library library;
    const std::size_t backbeat = addGroove(library, {}, {960, 2880});
    addGroove(library, {}, {1920});
    CHECK(groovesPlayed(library, {}) == std::set<std::size_t>{backbeat});
    Library without;
    addGroove(without, {}, {1920});
    CHECK(groovesPlayed(without, {}) == std::set<std::size_t>{0});
    Library fiveFour;
    const Meter five{5, 4};
    addGroove(fiveFour, five, {960, 2880});
    addGroove(fiveFour, five, {1920});
    CHECK(groovesPlayed(fiveFour, five) == std::set<std::size_t>{0, 1});
}

TEST_CASE("the drummer plays only grooves with a drum under the cymbals in every bar, when the style has any") {
    Library library;
    addGroove(library, {}, {});
    const std::size_t grounded = addGroove(library, {}, {1920});
    CHECK(groovesPlayed(library, {}) == std::set<std::size_t>{grounded});
    Library cymbalsOnly;
    addGroove(cymbalsOnly, {}, {});
    CHECK(groovesPlayed(cymbalsOnly, {}) == std::set<std::size_t>{0});
}
