#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <vector>

#include "emerick/drummer/device.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/region.hpp"
#include "params.hpp"

using namespace emerick::drummer;
using Json = nlohmann::json;

namespace {

constexpr emerick::core::Ticks kBar = 3840;

}  // namespace

TEST_CASE("the device state keeps the kit and comes back within range") {
    const auto parsed = parseDeviceState(saveDeviceState({.channel = 3}));
    REQUIRE(parsed);
    CHECK(parsed->channel == 3);
    CHECK(parseDeviceState(R"({"channel":99,"drumMap":"Polka"})")->channel == 16);
    CHECK_FALSE(parseDeviceState("[1, 2]"));
}

TEST_CASE("region settings out of range or of the wrong type come back within range") {
    Settings settings = settingsFromJson(
        Json::parse(
            R"({"style":"waltz","complexity":3,"fillBars":7,"swing":"fast","rightHand":"feet","feel":"triple"})"),
        77);
    CHECK(settings.style == Style::Rock);
    CHECK(settings.complexity == 1.0);
    CHECK(settings.fillBars == 2);
    CHECK(settings.swing == 50.0);
    CHECK_FALSE(settings.rightHand);
    CHECK(settings.feel == TimeFeel::Normal);
    CHECK(settings.seed == 77);
    settings.rightHand = RightHand::Ride;
    settings.feel = TimeFeel::Half;
    CHECK(settingsFromJson(settingsToJson(settings), 1) == settings);
}

TEST_CASE("a region follows another that ends at most half a bar before it starts, and an overlap cuts the earlier") {
    const std::vector<Region> regions = arranged({{.start = 0, .length = 10 * kBar},
                                                  {.start = (8 * kBar) + 100, .length = (4 * kBar) - 100},
                                                  {.start = 13 * kBar, .length = 2 * kBar}});
    REQUIRE(regions.size() == 3);
    CHECK(regions[0].length == (8 * kBar) + 100);
    const Song first = regionSong(regions, 0, {}, 120.0);
    CHECK(first.bars == 9);
    CHECK(first.fillIntoNext);
    const Song second = regionSong(regions, 1, {}, 120.0);
    CHECK(second.afterRegion);
    CHECK(second.bars == 4);
    CHECK_FALSE(second.fillIntoNext);
    CHECK_FALSE(regionSong(regions, 2, {}, 120.0).afterRegion);
    CHECK(arranged({{.start = 0, .length = kBar}, {.start = 0, .length = 2 * kBar}}).size() == 1);
}

TEST_CASE("the device params are the drum map and the channel, at fixed ids") {
    ParamValues values;
    storeState(values, {.channel = 4});
    CHECK(stateOf(values).channel == 4);
    CHECK(paramSpecAt(paramIndex(9).value()).name == "Drum map");
    CHECK(paramSpecAt(paramIndex(9).value()).choice);
    CHECK(paramSpecAt(paramIndex(10).value()).name == "Channel");
    CHECK(paramText(paramIndex(9).value(), 0.0) == "General MIDI");
    CHECK(paramFromText(paramIndex(10).value(), "7") == 7.0);
    CHECK_FALSE(paramIndex(0));
}

TEST_CASE("a region that overlaps another does not follow it") {
    const std::vector<Region> overlapping{{.start = 0, .length = 4 * kBar},
                                          {.start = (4 * kBar) - 100, .length = kBar}};
    CHECK_FALSE(regionSong(overlapping, 1, {}, 120.0).afterRegion);
    CHECK_FALSE(regionSong(overlapping, 0, {}, 120.0).fillIntoNext);
}
