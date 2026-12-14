#include "emerick/engine/song.hpp"

#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
#include <string>

namespace emerick::engine {

namespace {

constexpr Ticks kBar = 4 * core::kTicksPerQuarter;

Song fullSong() {
    Insert reverb{.id = "verb", .type = EffectType::reverb, .params = defaultParams(effectSpec(EffectType::reverb))};
    reverb.params[1] = 0.25F;
    Track lead{.id = "lead", .kind = TrackKind::audio, .gain = 0.5F, .pan = -0.25F, .outputBus = "drums"};
    lead.sends = {{.bus = "drums", .gain = 0.75F, .pre = true}};
    lead.inserts = {reverb};
    lead.audioClips = {{.path = "lead.calm.flac", .start = 0, .length = kBar, .gain = 2.0F, .tail = 4800},
                       {.path = "lead.boss.flac", .start = kBar, .length = 2 * kBar}};
    lead.automation = {{.target = AutomationTarget::insert,
                        .points = {{.tick = 0, .value = 0.5F}, {.tick = kBar, .value = 1.0F}},
                        .insert = "verb",
                        .param = 4}};
    lead.gameLanes = {{.target = AutomationTarget::gain,
                       .gameParam = "danger",
                       .points = {{.at = 0, .value = 0.25F, .curve = core::AutomationCurve::smooth}}},
                      {.target = AutomationTarget::send, .bus = "drums", .gameParam = "danger", .points = {}}};
    Track bus{.id = "drums", .kind = TrackKind::bus, .mute = true};
    return {.sampleRate = 44100.0,
            .tempo = {.bpm = 96.0, .meter = {.numerator = 3, .denominator = 4}},
            .masterGain = 0.8F,
            .panLaw = PanLaw::constantPower,
            .parts = {{.id = "calm",
                       .name = "Calm",
                       .role = "loop",
                       .range = {.start = 0, .end = kBar},
                       .loops = true,
                       .triggers = {},
                       .follows = {{.to = "boss", .chance = 3, .via = std::nullopt}}},
                      {.id = "boss",
                       .name = "Boss",
                       .role = "intro",
                       .range = {.start = kBar, .end = 3 * kBar},
                       .loops = false,
                       .triggers = {{.event = "fight", .from = "calm", .when = PartSync::beat, .via = "calm"}},
                       .follows = {}}},
            .params = {{.id = "danger", .name = "Danger", .minimum = -1, .maximum = 2, .defaultValue = 0.5}},
            .tracks = {{.name = "Lead", .toMaster = false, .track = lead},
                       {.name = "Drums", .toMaster = true, .track = bus}},
            .masterInserts = {}};
}

}  // namespace

TEST_CASE("a song reads back from its manifest as it was written") {
    Song song = fullSong();
    song.masterInserts = {
        {.id = "glue", .type = EffectType::limiter, .bypass = false, .params = {}, .plugin = nullptr}};
    const std::string json = songJson(song);
    const Song read = parseSong(json);

    CHECK(songJson(read) == json);
    CHECK(read.tempo == song.tempo);
    CHECK(read.tracks.front().track.automation.front().param == 4);
    CHECK(read.tracks.front().track.audioClips.front().tail == 4800);
    CHECK(read.parts.back().triggers.front().via == "calm");
    REQUIRE(read.masterInserts.size() == 1);
    CHECK(read.masterInserts.front().type == EffectType::limiter);
    CHECK(songSession(read, "out").masterInserts.size() == 1);
    CHECK(songAudioFiles(read) == std::vector<std::string>{"lead.boss.flac", "lead.calm.flac"});
}

TEST_CASE("a game event moves to its trigger's part, from the playing part first") {
    const Song song = fullSong();
    const auto change = songEventChange(song, "fight", &song.parts.front(), true);

    REQUIRE(change);
    CHECK(change->part == song.parts.back().range);
    CHECK(change->via == song.parts.front().range);
    CHECK(change->sync == PartSync::beat);
    CHECK_FALSE(change->loops);
    CHECK_FALSE(songEventChange(song, "fight", &song.parts.back(), true));
    CHECK(songPartAt(song, kBar + 1) == &song.parts.back());
}

TEST_CASE("a manifest that names a part it lacks or another format is refused") {
    const std::string json = songJson(fullSong());

    std::string unknownPart = json;
    unknownPart.replace(unknownPart.find("\"to\": \"boss\""), 12, "\"to\": \"gone\"");
    CHECK_THROWS_AS(parseSong(unknownPart), std::invalid_argument);
    std::string newer = json;
    newer.replace(newer.find("\"format\": 1"), 11, "\"format\": 9");
    CHECK_THROWS_AS(parseSong(newer), std::invalid_argument);
}

TEST_CASE("a manifest with an odd meter denominator or an upside down game parameter range is refused") {
    Song oddMeter = fullSong();
    oddMeter.tempo.meter.denominator = 3;
    CHECK_THROWS_AS(parseSong(songJson(oddMeter)), std::invalid_argument);
    oddMeter.tempo.meter.denominator = 64;
    CHECK_THROWS_AS(parseSong(songJson(oddMeter)), std::invalid_argument);

    Song upsideDown = fullSong();
    upsideDown.params.front().minimum = 3;
    CHECK_THROWS_AS(parseSong(songJson(upsideDown)), std::invalid_argument);
}

}  // namespace emerick::engine
