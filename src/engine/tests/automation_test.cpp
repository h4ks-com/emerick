#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <vector>

#include "emerick/engine/engine.hpp"
#include "rig.hpp"
#include "rt_effects.hpp"
#include "snapshot.hpp"

using namespace emerick::engine;
using namespace emerick::engine::test;
using Catch::Approx;
using emerick::core::AutomationCurve;

namespace {

// At the default 120 BPM a tick lasts 25 frames, so tick 960 plays at frame 24000.
constexpr Frames kFramesPerTick = 25;

struct Played {
    std::vector<float> left;
    std::vector<float> right;
};

Played play(const std::vector<AutomationLane>& lanes, PanLaw law = PanLaw::compensated) {
    TempFolder folder;
    const std::filesystem::path ones = folder.path / "ones.wav";
    writeWav(ones, std::vector<float>(48000, 1.0F));
    Rig rig;
    Track track{.id = "pad", .kind = TrackKind::audio};
    track.audioOut = {"keyboard", {1, 2}};
    track.audioClips = {{.path = ones, .start = 0, .length = 1920, .sourceOffset = 0, .gain = 1.0F}};
    track.automation = lanes;
    rig.engine.setSession({.tracks = {track}, .panLaw = law});
    playOnceReadAhead(rig);
    const Frames start = rig.audio.processedFrames();
    rig.audio.process(36000);
    const auto from = [&](int channel) {
        const auto output = rig.audio.output("keyboard", channel);
        return std::vector<float>(output.begin() + start, output.end());
    };
    return {from(1), from(2)};
}

double dbOf(float sample) { return 20.0 * std::log10(static_cast<double>(sample)); }

}  // namespace

TEST_CASE("gain automation ramps linearly in dB between two points and holds the last value after them") {
    const Played played = play({{.target = AutomationTarget::gain,
                                 .bus = {},
                                 .points = {{.tick = 0, .value = -24.0F}, {.tick = 960, .value = 0.0F}}}});
    for (const Frames frame : {Frames{6000}, Frames{12000}, Frames{18000}}) {
        INFO(frame);
        CHECK(dbOf(played.left.at(static_cast<std::size_t>(frame))) ==
              Approx(-24.0 + (24.0 * static_cast<double>(frame) / 24000.0)).margin(0.05));
    }
    CHECK(played.left.at(30000) == Approx(1.0F));
}

TEST_CASE("a hold point keeps its value until the next point, which takes over within one automation step") {
    const Played played = play(
        {{.target = AutomationTarget::gain,
          .bus = {},
          .points = {{.tick = 0, .value = 0.0F, .curve = AutomationCurve::hold}, {.tick = 480, .value = -12.0F}}}});
    const Frames step = 480 * kFramesPerTick;
    CHECK(played.left.at(static_cast<std::size_t>(step - 64)) == Approx(1.0F));
    CHECK(dbOf(played.left.at(static_cast<std::size_t>(step + 64))) == Approx(-12.0).margin(0.01));
}

TEST_CASE("pan automation moves the track from left to right") {
    const Played played = play({{.target = AutomationTarget::pan,
                                 .bus = {},
                                 .points = {{.tick = 0, .value = -1.0F}, {.tick = 960, .value = 1.0F}}}},
                               PanLaw::zeroDb);
    CHECK(played.left.at(6000) == Approx(1.0F));
    CHECK(played.right.at(6000) == Approx(0.5F).margin(0.01));
    CHECK(played.left.at(18000) == Approx(0.5F).margin(0.01));
    CHECK(played.right.at(18000) == Approx(1.0F));
}

TEST_CASE("mute automation silences the track from its point on without a click") {
    const Played played =
        play({{.target = AutomationTarget::mute,
               .bus = {},
               .points = {{.tick = 0, .value = 0.0F, .curve = AutomationCurve::hold}, {.tick = 480, .value = 1.0F}}}});
    CHECK(played.left.at(11000) == Approx(1.0F));
    CHECK(played.left.at(13000) == 0.0F);
    for (std::size_t frame = 1; frame < played.left.size(); ++frame) {
        REQUIRE(std::abs(played.left[frame] - played.left[frame - 1]) < 0.05F);
    }
}

namespace {

// A track playing a constant 1.0 whose gain a param lane sets from the game parameter "danger".
struct GameRun {
    TempFolder folder;
    Rig rig;
    Frames start = 0;

    GameRun(const std::vector<GamePoint>& points, float initial, Frames blockFrames = kBlock,
            const std::vector<AutomationLane>& timeLanes = {})
        : rig(blockFrames) {
        const std::filesystem::path ones = folder.path / "ones.wav";
        writeWav(ones, std::vector<float>(48000, 1.0F));
        Track track{.id = "pad", .kind = TrackKind::audio};
        track.audioOut = {"keyboard", {1, 2}};
        track.audioClips = {{.path = ones, .start = 0, .length = 1920, .sourceOffset = 0, .gain = 1.0F}};
        track.automation = timeLanes;
        track.gameLanes = {{.target = AutomationTarget::gain,
                            .bus = {},
                            .insert = {},
                            .param = 0,
                            .gameParam = "danger",
                            .points = points}};
        rig.engine.setSession({.tracks = {track}, .gameParams = {{.id = "danger", .value = initial}}});
        playOnceReadAhead(rig);
        start = rig.audio.processedFrames();
    }

    std::vector<float> played(Frames frames) {
        rig.audio.process(frames);
        const auto output = rig.audio.output("keyboard", 1);
        return std::vector<float>(output.begin() + start, output.end());
    }
};

}  // namespace

TEST_CASE("a param lane holds its first value below its first point, its last above and follows each curve between") {
    const std::vector<GamePoint> points{{.at = 0.2, .value = 0.0F, .curve = AutomationCurve::hold},
                                        {.at = 0.5, .value = -6.0F},
                                        {.at = 1.0, .value = -20.0F}};
    const auto gainAt = [&](float danger) { return GameRun(points, danger).played(2000).back(); };
    CHECK(gainAt(0.0F) == Approx(1.0F));
    CHECK(gainAt(0.4F) == Approx(1.0F));
    CHECK(dbOf(gainAt(0.5F)) == Approx(-6.0).margin(0.01));
    CHECK(dbOf(gainAt(0.75F)) == Approx(-13.0).margin(0.01));
    CHECK(dbOf(gainAt(1.0F)) == Approx(-20.0).margin(0.01));
}

TEST_CASE("a jump of the game value eases in over a few tens of milliseconds, with no step above the smoothing's") {
    GameRun run({{.at = 0.0, .value = 0.0F}, {.at = 1.0, .value = -20.0F}}, 0.0F);
    run.played(4800);
    run.rig.engine.setGameParam("danger", 1.0F);
    const std::vector<float> gain = run.played(24000);

    const auto jump = static_cast<std::size_t>(
        std::ranges::find_if(gain, [](float sample) { return sample < 0.9999F; }) - gain.begin());
    REQUIRE(jump > 0);
    REQUIRE(jump + 1000 < gain.size());
    const double stepShare = glideCoefficient(kGameSmoothingSeconds, kAutomationStep, kRate);
    const double biggestStep = 1.0 - std::pow(10.0, -20.0 * stepShare / 20.0);
    for (std::size_t frame = 1; frame < gain.size(); ++frame) {
        REQUIRE(std::abs(gain[frame] - gain[frame - 1]) <=
                static_cast<float>(biggestStep / static_cast<double>(kAutomationStep)) * 1.05F);
    }
    const auto timeConstant = static_cast<std::size_t>(kGameSmoothingSeconds * kRate);
    CHECK(dbOf(gain.at(jump + timeConstant)) == Approx(-20.0 * (1.0 - std::exp(-1.0))).margin(0.7));
    CHECK(dbOf(gain.back()) == Approx(-20.0).margin(0.05));
}

TEST_CASE("a param lane on the same target as a time lane wins") {
    GameRun run({{.at = 0.0, .value = -6.0F}}, 0.0F, kBlock,
                {{.target = AutomationTarget::gain, .bus = {}, .points = {{.tick = 0, .value = -24.0F}}}});
    CHECK(dbOf(run.played(4000).back()) == Approx(-6.0).margin(0.01));
}

TEST_CASE("the game value eases by the frames played, whatever the block size") {
    for (const Frames block : {Frames{7}, Frames{50}}) {
        INFO(block);
        GameRun run({{.at = 0.0, .value = 0.0F}, {.at = 1.0, .value = -20.0F}}, 0.0F, block);
        run.played((4800 / block) * block);
        run.rig.engine.setGameParam("danger", 1.0F);
        const Frames eased = (500 / block) * block;
        const double expected = -20.0 * (1.0 - std::exp(-static_cast<double>(eased) / (kGameSmoothingSeconds * kRate)));
        CHECK(dbOf(run.played(eased).back()) == Approx(expected).margin(0.2));
    }
}

TEST_CASE("setGameParam refuses a game parameter the session lacks") {
    GameRun run({{.at = 0.0, .value = 0.0F}}, 0.0F);
    CHECK_THROWS_AS(run.rig.engine.setGameParam("calm", 1.0F), std::invalid_argument);
}
