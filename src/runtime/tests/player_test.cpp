#include "emerick/player.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <string>
#include <vector>

#include "emerick/engine/part_change.hpp"
#include "emerick/engine/song.hpp"
#include "player_rig.hpp"

namespace emerick::engine {

namespace {

using namespace test;

using Catch::Approx;

}  // namespace

TEST_CASE("the player refuses to play before it has every audio file") {
    const PlayerHandle player = created(twoParts());
    REQUIRE(emerick_player_audio_count(player.get()) == 2);
    CHECK(std::string(emerick_player_audio_name(player.get(), 0)) == "calm.flac");
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);

    CHECK(emerick_player_play(player.get(), "calm") == -1);
    CHECK(std::string(emerick_player_last_error(player.get())) == "give the audio of fight.flac before playing");
    CHECK(emerick_player_set_audio(player.get(), "other.flac", nullptr, 0, 1, kRate) == -1);
    const float sample = 0.0F;
    CHECK(emerick_player_set_audio(player.get(), "calm.flac", &sample, 1, 1, kRate) == -1);
    CHECK(std::string(emerick_player_last_error(player.get())).contains("already given"));
}

TEST_CASE("the C API refuses a null player, an oversized buffer and a parameter value that is not finite") {
    CHECK(emerick_player_play(nullptr, "calm") == -1);
    CHECK(emerick_player_render(nullptr, nullptr, 0) == -1);
    CHECK(emerick_player_playing(nullptr) == 0);
    CHECK(emerick_player_audio_count(nullptr) == 0);
    CHECK(emerick_player_last_error(nullptr) == nullptr);

    Song song = twoParts();
    song.params = {{.id = "danger", .name = "Danger", .minimum = 0, .maximum = 1, .defaultValue = 0}};
    const PlayerHandle player = created(song);
    const float sample = 0.0F;
    CHECK(emerick_player_set_audio(player.get(), "calm.flac", &sample, std::numeric_limits<std::size_t>::max(), 2,
                                   kRate) == -1);
    give(player.get(), "calm.flac", kBarFrames, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    REQUIRE(emerick_player_play(player.get(), "calm") == 0);
    CHECK(emerick_player_set_param(player.get(), "danger", std::numeric_limits<double>::quiet_NaN()) == -1);
    CHECK(emerick_player_set_param(player.get(), "danger", 0.5) == 0);
}

TEST_CASE("a game parameter set before the first play holds from the first frame") {
    Song song = twoParts();
    song.params = {{.id = "danger", .name = "Danger", .minimum = 0, .maximum = 1, .defaultValue = 0}};
    song.tracks.front().track.gameLanes = {{.target = AutomationTarget::gain,
                                            .gameParam = "danger",
                                            .points = {{.at = 0.0, .value = 0.0F}, {.at = 1.0, .value = 1.0F}}}};
    const PlayerHandle player = created(song);
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    REQUIRE(emerick_player_set_param(player.get(), "Danger", 0.5) == 0);
    REQUIRE(emerick_player_set_param(player.get(), "nope", 0.5) == -1);
    REQUIRE(emerick_player_play(player.get(), "calm") == 0);
    CHECK(left(rendered(player.get(), 64), 0) > 0.1F);
}

TEST_CASE("the player plays a part, rings its clip's tail into the next loop and takes an event at the bar") {
    const PlayerHandle player = created(twoParts());
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    REQUIRE(emerick_player_play(player.get(), "Calm") == 0);

    const std::vector<float> first = rendered(player.get(), kBarFrames + 2 * kTail);
    CHECK(left(first, 0) == Approx(0.5F));
    CHECK(left(first, kBarFrames + kTail / 2) == Approx(1.0F));
    CHECK(left(first, kBarFrames + kTail + 1) == Approx(0.5F));
    CHECK(std::string(emerick_player_playing_part(player.get())) == "calm");

    CHECK(emerick_player_event(player.get(), "danger") == 1);
    CHECK(std::string(emerick_player_queued_part(player.get())) == "fight");
    const std::vector<float> second = rendered(player.get(), kBarFrames);
    const Frames boundary = kBarFrames - 2 * kTail;
    CHECK(left(second, boundary - 1) == Approx(0.5F));
    CHECK(left(second, boundary + 1) == Approx(0.75F));
    CHECK(left(second, boundary + kTail + 1) == Approx(0.25F));
    CHECK(std::string(emerick_player_playing_part(player.get())) == "fight");
    CHECK(emerick_player_queued_part(player.get()) == nullptr);
}

TEST_CASE("the player reports its playhead in ticks while it plays") {
    const PlayerHandle player = created(twoParts());
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    CHECK(emerick_player_position_ticks(player.get()) == 0);
    REQUIRE(emerick_player_play(player.get(), "Fight") == 0);
    CHECK(emerick_player_position_ticks(player.get()) == kBar);
    rendered(player.get(), kBarFrames / 2);
    CHECK(emerick_player_position_ticks(player.get()) == Approx(kBar + kBar / 2).margin(2));
    REQUIRE(emerick_player_stop(player.get()) == 0);
    CHECK(emerick_player_position_ticks(player.get()) == 0);
}

TEST_CASE("the player reports the tick a waiting change plays at") {
    const PlayerHandle player = created(twoParts());
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    CHECK(emerick_player_queued_at_ticks(player.get()) == -1);
    REQUIRE(emerick_player_play(player.get(), "Calm") == 0);
    rendered(player.get(), kBarFrames / 4);
    REQUIRE(emerick_player_event(player.get(), "danger") == 1);
    CHECK(emerick_player_queued_at_ticks(player.get()) == kBar);
    rendered(player.get(), kBarFrames);
    CHECK(emerick_player_queued_at_ticks(player.get()) == -1);
}

TEST_CASE("a part request starts a part while stopped and waits for its timing while a part plays") {
    const PlayerHandle player = created(twoParts());
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    CHECK(emerick_player_request(player.get(), "Calm", "bar", nullptr) == 0);
    CHECK(std::string(emerick_player_playing_part(player.get())) == "calm");
    rendered(player.get(), kBarFrames / 4);

    CHECK(emerick_player_request(player.get(), "Fight", "bar", nullptr) == 0);
    CHECK(std::string(emerick_player_queued_part(player.get())) == "fight");
    CHECK(emerick_player_queued_at_ticks(player.get()) == kBar);
    CHECK(std::string(emerick_player_playing_part(player.get())) == "calm");
    rendered(player.get(), kBarFrames);
    CHECK(std::string(emerick_player_playing_part(player.get())) == "fight");
    CHECK(emerick_player_queued_part(player.get()) == nullptr);

    CHECK(emerick_player_request(player.get(), "Calm", "now", nullptr) == 0);
    rendered(player.get(), 2 * kDeclickFrames);
    CHECK(std::string(emerick_player_playing_part(player.get())) == "calm");
    CHECK(emerick_player_request(player.get(), "Nope", "bar", nullptr) == -1);
    CHECK(emerick_player_request(player.get(), "Calm", "later", nullptr) == -1);
    CHECK(emerick_player_request(player.get(), "Calm", "bar", "Nope") == -1);
}

TEST_CASE("the player fades a clip out when a part change leaves it before its end") {
    constexpr Frames kDeclick = kDeclickFrames;
    Song song = twoParts();
    song.parts[1].triggers.front().when = PartSync::now;
    const PlayerHandle player = created(song);
    give(player.get(), "calm.flac", kBarFrames + kTail, 0.5F);
    give(player.get(), "fight.flac", kBarFrames, 0.25F);
    REQUIRE(emerick_player_play(player.get(), "calm") == 0);
    rendered(player.get(), kBarFrames / 2);

    REQUIRE(emerick_player_event(player.get(), "danger") == 1);
    const std::vector<float> after = rendered(player.get(), 2 * kDeclick);
    CHECK(left(after, 0) == Approx(0.75F));
    CHECK(left(after, kDeclick / 2) == Approx(0.5F));
    CHECK(left(after, kDeclick + 1) == Approx(0.25F));
}

TEST_CASE("the C API reports a manifest it cannot read") {
    std::string error(64, '\0');
    CHECK(emerick_player_create("{\"format\": 1}", error.data(), error.size()) == nullptr);
    CHECK(error.starts_with("the manifest is not valid"));
}

}  // namespace emerick::engine
