#include "emerick/drummer/render.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdlib>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"

using namespace emerick::drummer;
using emerick::core::Meter;
using emerick::core::Ticks;

namespace {

Library libraryOf(std::vector<Hit> hits) {
    Library library;
    library.bars.push_back({std::move(hits)});
    library.patterns.push_back({.kind = PatternKind::Beat, .firstBar = 0, .bars = 1});
    return library;
}

// A bar on the 16th grid, with a kick on every even step and a snare on every odd step.
Library straightLibrary() {
    std::vector<Hit> hits;
    for (Ticks step = 0; step < 16; ++step) {
        hits.push_back(
            {.offset = step * kSixteenth, .piece = step % 2 == 0 ? KitPiece::Kick : KitPiece::Snare, .velocity = 100});
    }
    return libraryOf(hits);
}

const std::vector<PlayedBar> kOneBar{{.pattern = 0, .barOfPattern = 0}};

}  // namespace

TEST_CASE("swing delays every odd 16th and leaves the even ones") {
    const std::vector<DrumEvent> events = render(straightLibrary(), kOneBar, {.swing = 75.0}, {});
    REQUIRE(events.size() == 16);
    CHECK(events[0].at == 0);
    CHECK(events[1].at == kSixteenth + kSixteenth / 2);
    CHECK(events[2].at == 2 * kSixteenth);
}

TEST_CASE("swing leaves a downbeat played half a 16th early on the downbeat") {
    const Library library = libraryOf({{.offset = -kSixteenth / 2, .piece = KitPiece::Kick, .velocity = 100}});
    const std::vector<PlayedBar> twoBars{{.pattern = 0, .barOfPattern = 0}, {.pattern = 0, .barOfPattern = 0}};
    const std::vector<DrumEvent> straight = render(library, twoBars, {}, {});
    const std::vector<DrumEvent> swung = render(library, twoBars, {.swing = 75.0}, {});
    CHECK(swung == straight);
}

TEST_CASE("a piece turned off is left out and a level scales its velocity") {
    Settings settings;
    settings.pieces.at(index(KitPiece::Snare)).on = false;
    settings.pieces.at(index(KitPiece::Kick)).level = 0.5;
    const std::vector<DrumEvent> events = render(straightLibrary(), kOneBar, settings, {});
    const int full = render(straightLibrary(), kOneBar, {}, {}).front().velocity;
    REQUIRE(events.size() == 8);
    CHECK(std::ranges::all_of(events, [&](const DrumEvent& event) {
        return event.piece == KitPiece::Kick && std::abs(event.velocity - (full / 2)) <= 1;
    }));
}

TEST_CASE("a piece at level 0 plays nothing") {
    Settings settings;
    settings.pieces.at(index(KitPiece::Snare)).level = 0.0;
    const std::vector<DrumEvent> events = render(straightLibrary(), kOneBar, settings, {});
    CHECK(events.size() == 8);
    CHECK(std::ranges::none_of(events, [](const DrumEvent& event) { return event.piece == KitPiece::Snare; }));
}

TEST_CASE("swing and humanize never push a hit past the song end") {
    const Library library = libraryOf({{.offset = 3840 - kSixteenth, .piece = KitPiece::Kick, .velocity = 100}});
    const std::vector<DrumEvent> events = render(library, kOneBar, {.swing = 100.0}, {});
    CHECK(events.empty());
}

TEST_CASE("a pattern shorter than the bar plays again to fill it") {
    const Library library = libraryOf({{.offset = 0, .piece = KitPiece::Kick, .velocity = 100}});
    const std::vector<DrumEvent> events = render(library, kOneBar, {}, Meter{12, 4});
    REQUIRE(events.size() == 3);
    CHECK(events[1].at == 3840);
    CHECK(events[2].at == 7680);
}

TEST_CASE("a fill plays the groove it replaces until its first hit") {
    Library library = libraryOf({});
    for (Ticks eighth = 0; eighth < 8; ++eighth) {
        library.bars.front().hits.push_back({.offset = eighth * 480, .piece = KitPiece::HiHatClosed, .velocity = 80});
    }
    library.bars.push_back({{{.offset = 2880, .piece = KitPiece::TomHigh, .velocity = 100},
                             {.offset = 3360, .piece = KitPiece::TomFloor, .velocity = 100}}});
    library.patterns.push_back({.kind = PatternKind::Fill, .firstBar = 1, .bars = 1});
    const std::vector<PlayedBar> fill{{.pattern = 1, .barOfPattern = 0, .groove = 0, .grooveBar = 0}};
    const std::vector<DrumEvent> events = render(library, fill, {}, {});
    CHECK(std::ranges::count_if(events, [](const DrumEvent& event) { return event.piece == KitPiece::HiHatClosed; }) ==
          6);
    CHECK(std::ranges::none_of(
        events, [](const DrumEvent& event) { return event.piece == KitPiece::HiHatClosed && event.at >= 2880; }));
    CHECK(std::ranges::count_if(events, [](const DrumEvent& event) { return event.piece != KitPiece::HiHatClosed; }) ==
          2);
}

TEST_CASE("swing in double time swings each half bar's own 16ths and keeps the hits in order") {
    const std::vector<PlayedBar> twoHalves{{.pattern = 0, .barOfPattern = 0}, {.pattern = 0, .barOfPattern = 0}};
    const std::vector<DrumEvent> events =
        render(straightLibrary(), twoHalves, {.feel = TimeFeel::Double, .swing = 75.0}, {});
    REQUIRE(events.size() == 32);
    for (std::size_t at = 1; at < events.size(); ++at) {
        CAPTURE(at);
        CHECK(events[at - 1].at < events[at].at);
    }
    CHECK(events[1].at == (kSixteenth + (kSixteenth / 2)) / 2);
}

TEST_CASE("swing in half time swings the stretched 16ths") {
    const std::vector<DrumEvent> straight = render(straightLibrary(), kOneBar, {.feel = TimeFeel::Half}, {});
    const std::vector<DrumEvent> swung =
        render(straightLibrary(), kOneBar, {.feel = TimeFeel::Half, .swing = 75.0}, {});
    REQUIRE(swung.size() == 16);
    CHECK(swung != straight);
    CHECK(swung[1].at == 2 * (kSixteenth + (kSixteenth / 2)));
}

namespace {

std::vector<Hit> hatsOn(Ticks grid) {
    std::vector<Hit> hats;
    for (Ticks at = 0; at < 3840; at += grid) {
        hats.push_back({.offset = at, .piece = KitPiece::HiHatClosed, .velocity = 80});
    }
    return hats;
}

// Two bars of one recording with hats on every 16th, a kick on 1 and 3 and a snare on 2 and 4; the first ghosts on
// step 14 and the second on steps 6 and 8.
Library ghostedLibrary() {
    Library library;
    for (const std::vector<Ticks>& ghosts : {std::vector<Ticks>{14}, std::vector<Ticks>{6, 8}}) {
        std::vector<Hit> hits = hatsOn(kSixteenth);
        for (const Ticks step : {0, 8}) {
            hits.push_back({.offset = step * kSixteenth, .piece = KitPiece::Kick, .velocity = 100});
        }
        for (const Ticks step : {4, 12}) {
            hits.push_back({.offset = step * kSixteenth, .piece = KitPiece::Snare, .velocity = 100});
        }
        for (const Ticks step : ghosts) {
            hits.push_back({.offset = step * kSixteenth, .piece = KitPiece::SnareGhost, .velocity = 30});
        }
        library.patterns.push_back(
            {.kind = PatternKind::Beat, .family = 1, .firstBar = library.bars.size(), .bars = 1});
        library.bars.push_back({std::move(hits)});
    }
    return library;
}

std::vector<Ticks> ticksOf(const std::vector<DrumEvent>& events, KitPiece piece) {
    std::vector<Ticks> ticks;
    for (const DrumEvent& event : events) {
        if (event.piece == piece) {
            ticks.push_back(event.at);
        }
    }
    return ticks;
}

}  // namespace

TEST_CASE("low complexity plays the hats on the 8ths, the lowest on the beats, and drops the ghosts") {
    const Library library = ghostedLibrary();
    const std::vector<DrumEvent> sparse = render(library, kOneBar, {.complexity = 0.2}, {});
    CHECK(ticksOf(sparse, KitPiece::HiHatClosed) == std::vector<Ticks>{0, 480, 960, 1440, 1920, 2400, 2880, 3360});
    CHECK(ticksOf(sparse, KitPiece::SnareGhost).empty());
    const std::vector<DrumEvent> sparsest = render(library, kOneBar, {.complexity = 0.1}, {});
    CHECK(ticksOf(sparsest, KitPiece::HiHatClosed) == std::vector<Ticks>{0, 960, 1920, 2880});
}

TEST_CASE("high complexity adds the ghosts the recording played often on steps the drums leave free") {
    const std::vector<DrumEvent> busy = render(ghostedLibrary(), kOneBar, {.complexity = 0.8}, {});
    CHECK(ticksOf(busy, KitPiece::SnareGhost) == std::vector<Ticks>{6 * kSixteenth, 14 * kSixteenth});
}

TEST_CASE("loudness scales a ghost no higher than the ghost ceiling") {
    const Library library = libraryOf({{.offset = 0, .piece = KitPiece::Kick, .velocity = 20},
                                       {.offset = 960, .piece = KitPiece::SnareGhost, .velocity = 40}});
    const std::vector<DrumEvent> events = render(library, kOneBar, {.loudness = 1.0}, {});
    REQUIRE(ticksOf(events, KitPiece::SnareGhost).size() == 1);
    CHECK(events.back().velocity <= kGhostMaxVelocity);
    CHECK(events.front().velocity > kGhostMaxVelocity);
}

TEST_CASE("a fill's groove prelude plays the groove's own hats and keeps to the complexity") {
    Library library = libraryOf(hatsOn(2 * kSixteenth));
    std::vector<Hit> variation = hatsOn(kSixteenth);
    variation.push_back({.offset = 480, .piece = KitPiece::SnareGhost, .velocity = 30});
    library.bars.push_back({variation});
    library.patterns.push_back({.kind = PatternKind::Beat, .firstBar = 1, .bars = 1});
    library.bars.push_back({{{.offset = 2880, .piece = KitPiece::TomHigh, .velocity = 100}}});
    library.patterns.push_back({.kind = PatternKind::Fill, .firstBar = 2, .bars = 1});
    const std::vector<PlayedBar> fill{{.pattern = 2, .groove = 1, .grooveBar = 0, .grooveTimeFrom = 0}};
    const std::vector<DrumEvent> plain = render(library, fill, {}, {});
    CHECK(ticksOf(plain, KitPiece::HiHatClosed) == std::vector<Ticks>{0, 480, 960, 1440, 1920, 2400});
    CHECK(ticksOf(plain, KitPiece::SnareGhost).size() == 1);
    const std::vector<DrumEvent> sparsest = render(library, fill, {.complexity = 0.1}, {});
    CHECK(ticksOf(sparsest, KitPiece::HiHatClosed) == std::vector<Ticks>{0, 960, 1920});
    CHECK(ticksOf(sparsest, KitPiece::SnareGhost).empty());
}
