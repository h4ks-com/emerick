#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <ranges>
#include <vector>

#include "emerick/engine/engine.hpp"
#include "emerick/engine/part_change.hpp"
#include "rig.hpp"

using namespace emerick::engine;
using namespace emerick::engine::test;
using Catch::Approx;

namespace {

// At 120 BPM a beat of 960 ticks lasts 24000 frames and a 4/4 bar 96000.
const emerick::core::TempoMap kTempo{120.0, {4, 4}};
constexpr Ticks kBeatTicks = 960;
constexpr Ticks kBarTicks = 3840;
constexpr Frames kBar = 96000;
constexpr Frames kBeat = 24000;
constexpr float kRampStep = 1e-5F;
const std::vector<std::uint8_t> kRestart{0xF0, 0x43, 0x7E, 0x00, 0x09, 0x7F, 0xF7};

TimeRange bars(int first, int count) { return {.start = first * kBarTicks, .end = (first + count) * kBarTicks}; }

}  // namespace

TEST_CASE("a part change while stopped moves to the part, and playing loops the part over the cycle") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo, .cycle = {.start = 0, .end = 3 * kBarTicks}});
    rig.engine.changePart({.part = bars(2, 2)});
    rig.audio.process(kBlock);
    CHECK(rig.engine.position().frames == 2 * kBar);
    CHECK_FALSE(rig.engine.pendingPartChange());

    rig.engine.play();
    rig.audio.process(2 * kBar + 1000);
    CHECK(rig.engine.position().frames == 2 * kBar + 1000);
}

TEST_CASE("a part change while playing waits for the next bar line, beat or loop end, and the newest one wins") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = bars(0, 2)});
    rig.engine.play();
    rig.audio.process(kBar + 1000);

    rig.engine.changePart({.part = bars(4, 1), .sync = PartSync::beat});
    rig.engine.changePart({.part = bars(6, 1), .sync = PartSync::bar});
    rig.audio.process(kBlock);
    CHECK(rig.engine.pendingPartChange() == 2 * kBarTicks);
    rig.audio.process(kBar - 1000);
    CHECK(rig.engine.position().frames == 6 * kBar + kBlock);
    CHECK_FALSE(rig.engine.pendingPartChange());

    rig.engine.changePart({.part = bars(2, 1), .sync = PartSync::end});
    rig.audio.process(kBar);
    CHECK(rig.engine.position().frames == 2 * kBar + kBlock);

    rig.engine.changePart({.part = bars(8, 1), .sync = PartSync::beat});
    rig.audio.process(kBeat);
    CHECK(rig.engine.position().frames == 8 * kBar + kBlock);
}

TEST_CASE("a change via a fill plays the fill once at the bar line and then loops the new part") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    rig.audio.process(kBeat);

    rig.engine.changePart({.part = bars(4, 2), .via = bars(2, 1)});
    rig.audio.process(kBar - kBeat + 1000);
    CHECK(rig.engine.position().frames == 2 * kBar + 1000);
    rig.audio.process(kBar);
    CHECK(rig.engine.position().frames == 4 * kBar + 1000);
    rig.audio.process(2 * kBar);
    CHECK(rig.engine.position().frames == 4 * kBar + 1000);
}

TEST_CASE("a part that does not loop plays straight on, and locate or stop ends the part loop") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = bars(1, 1), .loops = false});
    rig.engine.play();
    rig.audio.process(2 * kBar);
    CHECK(rig.engine.position().frames == 3 * kBar);

    rig.engine.changePart({.part = bars(0, 1), .sync = PartSync::now});
    rig.audio.process(kBlock);
    rig.engine.locate(4 * kBarTicks);
    rig.audio.process(2 * kBar);
    CHECK(rig.engine.position().frames == 6 * kBar);

    rig.engine.changePart({.part = bars(6, 1), .sync = PartSync::now});
    rig.audio.process(kBlock);
    rig.engine.stop();
    rig.engine.play();
    rig.audio.process(2 * kBar);
    CHECK(rig.engine.position().frames == 8 * kBar + kBlock);
}

TEST_CASE("a change waits no longer than the end of the loop that plays, so a short loop never holds it back") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = {.start = 0, .end = 3 * kBeatTicks}});
    rig.engine.play();
    rig.audio.process(2 * kBeat + 1000);
    rig.engine.changePart({.part = bars(4, 1), .sync = PartSync::bar});
    rig.audio.process(kBeat);
    CHECK(rig.engine.position().frames == 4 * kBar + 1000);
}

TEST_CASE("a newer change without a fill drops the jump an earlier fill would take") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    rig.audio.process(kBeat);
    rig.engine.changePart({.part = bars(4, 1), .via = bars(2, 1)});
    rig.engine.changePart({.part = bars(6, 2)});
    rig.audio.process(3 * kBar);
    CHECK(rig.engine.position().frames == 6 * kBar + kBeat);
}

TEST_CASE("a change on the end of a part that plays once waits for that end") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = bars(1, 2), .loops = false});
    rig.engine.play();
    rig.audio.process(kBar);
    rig.engine.changePart({.part = bars(6, 1), .sync = PartSync::end});
    rig.audio.process(kBlock);
    CHECK(rig.engine.pendingPartChange() == 3 * kBarTicks);
    rig.audio.process(kBar + 1000);
    CHECK(rig.engine.position().frames == 6 * kBar + kBlock + 1000);
}

TEST_CASE("recording drops a queued part change and the part loop") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.changePart({.part = bars(0, 1)});
    rig.engine.play();
    rig.audio.process(kBeat);
    rig.engine.changePart({.part = bars(4, 1)});
    rig.engine.setRecording(true);
    rig.audio.process(kBlock);
    CHECK_FALSE(rig.engine.pendingPartChange());
    rig.engine.setRecording(false);
    rig.audio.process(kBar);
    CHECK(rig.engine.position().frames == kBar + kBeat + kBlock);
}

TEST_CASE("while recording, a part change leaves the take running straight on") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo});
    rig.engine.setRecording(true);
    rig.engine.play();
    rig.audio.process(kBlock);
    rig.engine.changePart({.part = bars(4, 1), .sync = PartSync::now});
    rig.audio.process(kBar);
    CHECK(rig.engine.position().frames == kBar + kBlock);
    CHECK_FALSE(rig.engine.pendingPartChange());
}

TEST_CASE("a part that does not loop plays past the cycle end, and part jumps leave out the cycle's restart messages") {
    Rig rig;
    rig.engine.setSession({.tempo = kTempo,
                           .clockPorts = {kPort1},
                           .cycle = {.start = 0, .end = 2 * kBarTicks, .restart = {{kPort1, kRestart, {}}}}});
    rig.engine.changePart({.part = bars(1, 1), .loops = false});
    rig.engine.play();
    rig.audio.process(2 * kBar);
    CHECK(rig.engine.position().frames == 3 * kBar);

    rig.engine.changePart({.part = bars(0, 1), .sync = PartSync::now});
    rig.audio.process(kBlock);
    CHECK(rig.engine.position().frames == kBlock);
    REQUIRE(waitFor([&] { return rig.engine.midiFlushed(); }));
    CHECK(
        std::ranges::none_of(rig.midi.sent(kPort1), [](const SentMidi& message) { return message.bytes == kRestart; }));
}

TEST_CASE("audio plays a part start right after the jump while the stream reads ahead again") {
    const TempFolder folder;
    const auto ramp = folder.path / "ramp.wav";
    writeWav(ramp, std::views::iota(0, 96000) | std::views::transform([](int frame) {
                       return static_cast<float>(frame) * kRampStep;
                   }) | std::ranges::to<std::vector>());
    Track track{.id = "loop", .kind = TrackKind::audio};
    track.audioOut = {"keyboard", {1}};
    track.audioClips.push_back({.path = ramp, .start = 0, .length = kBarTicks, .sourceOffset = 0, .gain = 1.0F});
    Rig rig;
    rig.engine.setSession({.tempo = kTempo,
                           .tracks = {track},
                           .parts = {{.range = {.start = 3 * kBeatTicks, .end = 4 * kBeatTicks}, .follows = {}}}});
    playOnceReadAhead(rig);
    rig.audio.process(kBlock);
    const Frames left = rig.engine.position().frames;
    rig.engine.changePart({.part = {.start = 3 * kBeatTicks, .end = kBarTicks}, .sync = PartSync::now});
    const Frames jumped = rig.audio.processedFrames();
    rig.audio.process(4000);

    // The clip the jump leaves fades out over the declick on top of the part's start.
    constexpr Frames kDeclick = kDeclickFrames;
    const auto output = rig.audio.output("keyboard", 1);
    for (Frames after = 0; after < 4000; after += 97) {
        const float fading = after < kDeclick ? static_cast<float>(left + after) * kRampStep *
                                                    (1.0F - (static_cast<float>(after) / static_cast<float>(kDeclick)))
                                              : 0.0F;
        CHECK(output[static_cast<std::size_t>(jumped + after)] ==
              Approx((static_cast<float>(3 * kBeat + after) * kRampStep) + fading));
    }
}
