#pragma once

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "emerick/engine/song.hpp"
#include "emerick/player.h"

namespace emerick::engine::test {

inline constexpr double kRate = 48000.0;
// At 240 bpm a 4/4 bar lasts one second.
inline constexpr Frames kBarFrames = 48000;
inline constexpr Ticks kBar = 4 * core::kTicksPerQuarter;
inline constexpr Frames kTail = 1000;

struct Destroy {
    void operator()(EmerickPlayer* player) const { emerick_player_destroy(player); }
};
using PlayerHandle = std::unique_ptr<EmerickPlayer, Destroy>;

// Two looping parts of one bar, each a constant level so the output tells which plays, and the calm part's clip rings
// on past its end.
inline Song twoParts(double sampleRate = kRate) {
    Track music{.id = "music", .kind = TrackKind::audio};
    music.audioClips = {{.path = "calm.flac", .start = 0, .length = kBar, .tail = kTail},
                        {.path = "fight.flac", .start = kBar, .length = kBar}};
    return {.sampleRate = sampleRate,
            .tempo = {.bpm = 240.0, .meter = {}},
            .parts = {{.id = "calm", .name = "Calm", .role = "loop", .range = {.start = 0, .end = kBar}},
                      {.id = "fight",
                       .name = "Fight",
                       .role = "loop",
                       .range = {.start = kBar, .end = 2 * kBar},
                       .triggers = {{.event = "danger", .from = std::nullopt, .when = PartSync::bar}}}},
            .tracks = {{.name = "Music", .toMaster = true, .track = music}}};
}

inline PlayerHandle createdFromManifest(const std::string& manifest) {
    std::string error(256, '\0');
    PlayerHandle player(emerick_player_create(manifest.c_str(), error.data(), error.size()));
    INFO(error.c_str());
    REQUIRE(player);
    return player;
}

inline PlayerHandle created(const Song& song) { return createdFromManifest(songJson(song)); }

inline void give(EmerickPlayer* player, const char* name, const std::vector<float>& samples) {
    REQUIRE(emerick_player_set_audio(player, name, samples.data(), samples.size(), 1,
                                     emerick_player_sample_rate(player)) == 0);
}

inline void give(EmerickPlayer* player, const char* name, Frames frames, float level) {
    give(player, name, std::vector<float>(static_cast<std::size_t>(frames), level));
}

inline std::vector<float> rendered(EmerickPlayer* player, Frames frames) {
    std::vector<float> out(static_cast<std::size_t>(frames) * 2);
    REQUIRE(emerick_player_render(player, out.data(), static_cast<std::size_t>(frames)) == 0);
    return out;
}

inline float left(const std::vector<float>& out, Frames frame) { return out[static_cast<std::size_t>(frame) * 2]; }

}  // namespace emerick::engine::test
