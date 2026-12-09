#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "emerick/engine/engine.hpp"
#include "rig.hpp"

using namespace emerick::engine;
using namespace emerick::engine::test;

namespace {

const emerick::core::TempoMap kTempo{120.0, {4, 4}};
constexpr Ticks kBarTicks = 3840;
constexpr Frames kBar = 96000;

TimeRange bars(int first, int count) { return {.start = first * kBarTicks, .end = (first + count) * kBarTicks}; }

FollowAction followTo(int bar, std::uint32_t chance) {
    return {.to = bars(bar, 1), .loops = true, .via = std::nullopt, .chance = chance};
}

std::vector<std::size_t> picks(const std::vector<FollowAction>& actions, std::uint64_t seed, int count) {
    std::vector<std::size_t> indexes;
    for (int draw = 0; draw < count; ++draw) {
        const FollowAction* picked = pickFollow(actions, seed);
        indexes.push_back(static_cast<std::size_t>(picked - actions.data()));
    }
    return indexes;
}

// The bar the playhead sits in after each bar of play, which tells where the parts led.
std::vector<int> walk(Session session, std::uint64_t seed, int count) {
    Rig rig;
    rig.engine.setSession(std::move(session));
    rig.engine.setFollowSeed(seed);
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    std::vector<int> visited;
    for (int step = 0; step < count; ++step) {
        rig.audio.process(kBar);
        visited.push_back(static_cast<int>(rig.engine.position().frames / kBar));
    }
    return visited;
}

Session followSession(std::vector<FollowAction> actions) {
    return {.tempo = kTempo, .parts = {{.range = bars(0, 1), .follows = std::move(actions)}}};
}

}  // namespace

TEST_CASE("a fixed seed picks the same follow actions every time, in proportion to their chance") {
    const std::vector<FollowAction> actions{followTo(1, 1), followTo(2, 3)};
    const auto first = picks(actions, 42, 400);
    CHECK(first == picks(actions, 42, 400));
    CHECK(first != picks(actions, 43, 400));
    const auto heavy = static_cast<int>(std::ranges::count(first, std::size_t{1}));
    CHECK(heavy > 250);
    CHECK(heavy < 350);
}

TEST_CASE("a follow action with no chance is never picked, and none with a chance picks nothing") {
    const std::vector<FollowAction> actions{followTo(1, 0), followTo(2, 2), followTo(3, 0)};
    const auto indexes = picks(actions, 7, 200);
    CHECK(std::ranges::all_of(indexes, [](std::size_t index) { return index == 1; }));

    std::uint64_t seed = 7;
    CHECK(pickFollow(std::vector<FollowAction>{followTo(1, 0)}, seed) == nullptr);
    CHECK(pickFollow({}, seed) == nullptr);
}

TEST_CASE("a part plays its follow action at its end, and the same seed walks the same parts") {
    const auto first = walk(followSession({followTo(1, 1), followTo(2, 1)}), 5, 1);
    REQUIRE(first.size() == 1);
    CHECK((first.front() == 1 || first.front() == 2));
    CHECK(walk(followSession({followTo(3, 1)}), 5, 1) == std::vector<int>{3});

    const Session session{.tempo = kTempo,
                          .parts = {{.range = bars(0, 1), .follows = {followTo(1, 1), followTo(0, 1)}},
                                    {.range = bars(1, 1), .follows = {followTo(0, 1)}}}};
    const auto walked = walk(session, 11, 8);
    CHECK(walked == walk(session, 11, 8));
    CHECK(std::ranges::all_of(walked, [](int bar) { return bar == 0 || bar == 1; }));
}

TEST_CASE("a follow action plays its via part first, and a part with no follow action still loops") {
    Session session = followSession({{.to = bars(3, 1), .loops = true, .via = bars(2, 1), .chance = 1}});
    Rig rig;
    rig.engine.setSession(std::move(session));
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    rig.audio.process(kBar + 1000);
    CHECK(rig.engine.position().frames == 2 * kBar + 1000);
    rig.audio.process(kBar);
    CHECK(rig.engine.position().frames == 3 * kBar + 1000);
    rig.audio.process(kBar);
    CHECK(rig.engine.position().frames == 3 * kBar + 1000);

    CHECK(walk({.tempo = kTempo}, 1, 3) == std::vector<int>{0, 0, 0});
}

TEST_CASE("the pending target is the part a via part, a change or a follow action leads to") {
    Rig rig;
    rig.engine.setSession(followSession({{.to = bars(5, 1), .loops = true, .via = bars(2, 1), .chance = 1}}));
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    rig.audio.process(kBar / 2);
    CHECK_FALSE(rig.engine.pendingPartTarget());

    rig.audio.process(kBar / 2 + 1000);
    CHECK(rig.engine.pendingPartChange() == 3 * kBarTicks);
    CHECK(rig.engine.pendingPartTarget() == 5 * kBarTicks);

    rig.audio.process(kBar);
    CHECK_FALSE(rig.engine.pendingPartTarget());

    rig.engine.changePart({.part = bars(7, 1), .via = bars(6, 1), .sync = PartSync::end});
    rig.audio.process(kBlock);
    CHECK(rig.engine.pendingPartTarget() == 6 * kBarTicks);
}

TEST_CASE("a part change that waits beats a follow action") {
    Rig rig;
    rig.engine.setSession(followSession({followTo(1, 1)}));
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    rig.audio.process(kBar / 2);
    rig.engine.changePart({.part = bars(5, 1), .sync = PartSync::end});
    rig.audio.process(kBar / 2 + 1000);
    CHECK(rig.engine.position().frames == 5 * kBar + 1000);
}
