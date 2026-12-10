#include "emerick/player.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "emerick/engine/song.hpp"

namespace emerick::engine {

namespace {

using Catch::Approx;

constexpr double kRate = 48000.0;
// At 240 bpm a 4/4 bar lasts one second.
constexpr Frames kBarFrames = 48000;
constexpr Ticks kBar = 4 * core::kTicksPerQuarter;
constexpr Frames kTail = 1000;

struct Destroy {
    void operator()(EmerickPlayer* player) const { emerick_player_destroy(player); }
};
using PlayerHandle = std::unique_ptr<EmerickPlayer, Destroy>;

// Two looping parts of one bar, each a constant level so the output tells which plays, and the calm part's clip rings
// on past its end.
Song twoParts() {
    Track music{.id = "music", .kind = TrackKind::audio};
    music.audioClips = {{.path = "calm.flac", .start = 0, .length = kBar, .tail = kTail},
                        {.path = "fight.flac", .start = kBar, .length = kBar}};
    return {.sampleRate = kRate,
            .tempo = {.bpm = 240.0, .meter = {}},
            .parts = {{.id = "calm", .name = "Calm", .role = "loop", .range = {.start = 0, .end = kBar}},
                      {.id = "fight",
                       .name = "Fight",
                       .role = "loop",
                       .range = {.start = kBar, .end = 2 * kBar},
                       .triggers = {{.event = "danger", .from = std::nullopt, .when = PartSync::bar}}}},
            .tracks = {{.name = "Music", .toMaster = true, .track = music}}};
}

PlayerHandle created(const Song& song) {
    std::string error(256, '\0');
    PlayerHandle player(emerick_player_create(songJson(song).c_str(), error.data(), error.size()));
    INFO(error.c_str());
    REQUIRE(player);
    return player;
}

void give(EmerickPlayer* player, const char* name, Frames frames, float level) {
    const std::vector<float> samples(static_cast<std::size_t>(frames), level);
    REQUIRE(emerick_player_set_audio(player, name, samples.data(), samples.size(), 1, kRate) == 0);
}

std::vector<float> rendered(EmerickPlayer* player, Frames frames) {
    std::vector<float> out(static_cast<std::size_t>(frames) * 2);
    REQUIRE(emerick_player_render(player, out.data(), static_cast<std::size_t>(frames)) == 0);
    return out;
}

float left(const std::vector<float>& out, Frames frame) { return out[static_cast<std::size_t>(frame) * 2]; }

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

TEST_CASE("the player fades a clip out when a part change leaves it before its end") {
    // The engine's declick length.
    constexpr Frames kDeclick = 256;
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
