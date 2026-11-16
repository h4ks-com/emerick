#include "emerick/drummer/region.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <iterator>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "shipped_library.hpp"

using namespace emerick::drummer;
using emerick::core::Ticks;

namespace {

constexpr Ticks kBar = 3840;

}  // namespace

TEST_CASE("regions play only inside themselves, each walked on its own") {
    const std::vector<Region> regions{{.start = 2 * kBar, .length = 4 * kBar, .settings = {.seed = 3}},
                                      {.start = 10 * kBar, .length = (2 * kBar) + 1000, .settings = {.seed = 4}}};
    const std::vector<DrumEvent> events = regionEvents(shippedLibrary(), regions, {}, 120.0);
    REQUIRE_FALSE(events.empty());
    for (const DrumEvent& event : events) {
        const bool inside = std::ranges::any_of(regions, [&](const Region& region) {
            return event.at >= region.start && event.at < region.start + region.length;
        });
        CHECK(inside);
    }
    const std::vector<Region> alone{regions.back()};
    const auto later = [](const DrumEvent& event) { return event.at >= 10 * kBar; };
    CHECK(std::ranges::count_if(events, later) ==
          static_cast<std::ptrdiff_t>(regionEvents(shippedLibrary(), alone, {}, 120.0).size()));
}

TEST_CASE("a region right after another starts with a crash and a kick after its fill") {
    const std::vector<Region> regions{{.start = 0, .length = 4 * kBar, .settings = {.fillAmount = 0.0, .seed = 3}},
                                      {.start = 4 * kBar, .length = 4 * kBar, .settings = {.seed = 4}}};
    const std::vector<DrumEvent> events = regionEvents(shippedLibrary(), regions, {}, 120.0);
    const auto onDownbeat = [&](KitPiece piece) {
        return std::ranges::any_of(events, [&](const DrumEvent& event) {
            return event.piece == piece && event.at >= 4 * kBar && event.at <= (4 * kBar) + (kSixteenth / 2);
        });
    };
    CHECK((onDownbeat(KitPiece::Crash) || onDownbeat(KitPiece::Crash2)));
    CHECK(onDownbeat(KitPiece::Kick));
}

TEST_CASE("a region that starts off the bar line plays on the song's bar grid") {
    const Settings settings{.fillAmount = 1.0, .swing = 60.0, .seed = 9};
    const std::vector<Region> onBar{{.start = 2 * kBar, .length = 6 * kBar, .settings = settings}};
    const std::vector<Region> offBar{{.start = (2 * kBar) + 960, .length = (6 * kBar) - 960, .settings = settings}};
    const std::vector<DrumEvent> whole = regionEvents(shippedLibrary(), onBar, {}, 120.0);
    std::vector<DrumEvent> expected;
    std::ranges::copy_if(whole, std::back_inserter(expected),
                         [](const DrumEvent& event) { return event.at >= (2 * kBar) + 960; });
    CHECK(regionEvents(shippedLibrary(), offBar, {}, 120.0) == expected);
}

TEST_CASE("the walk cache plays what a fresh walk plays") {
    const std::vector<Region> regions{{.start = 0, .length = 4 * kBar, .settings = {.seed = 3}},
                                      {.start = 4 * kBar, .length = 4 * kBar, .settings = {.swing = 66.0, .seed = 4}}};
    WalkCache cache;
    CHECK(cache.events(shippedLibrary(), regions, {}, 120.0) == regionEvents(shippedLibrary(), regions, {}, 120.0));
    CHECK(cache.events(shippedLibrary(), regions, {}, 120.0) == regionEvents(shippedLibrary(), regions, {}, 120.0));
}
