#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/plugin_actions.hpp"
#include "emerick/app/plugin_catalog.hpp"
#include "emerick/player.h"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

// At the default 120 BPM in 4/4 a bar lasts 2 seconds.
constexpr core::Frames kBarFrames = 96000;
// The offline render's chunk and block, which the player copies so lanes step on the same frames.
constexpr core::Frames kChunk = 24000;
constexpr core::Frames kRenderBlock = 512;

struct ExportRig : ProjectRig {
    ExportRig() {
        registerPluginActions(registry, nav, catalog);
        registerInstrumentActions(registry, *controller, nav, catalog);
        registry.setSetting(kClapFoldersSetting, Json::array({EMERICK_TEST_CLAP_EFFECT_FOLDER}));
        run("plugins.rescan");
    }

    PluginCatalog catalog{{.cacheFolder = path("cache"),
                           .scanner = EMERICK_PLUGIN_SCANNER,
                           .folders = {},
                           .timeout = std::chrono::seconds(2)}};
};

std::string barAt(int bar) { return std::format("{}.1.0", bar); }

std::vector<float> sine(double hz, float level) {
    std::vector<float> samples(static_cast<std::size_t>(kBarFrames));
    for (std::size_t frame = 0; frame < samples.size(); ++frame) {
        samples[frame] =
            level * static_cast<float>(std::sin(2 * std::numbers::pi * hz * static_cast<double>(frame) / kRate));
    }
    return samples;
}

void addClip(const ExportRig& rig, const std::string& track, const std::string& name, int bar,
             const std::vector<float>& samples) {
    writeWav(rig.path(name + ".wav"), {samples}, kRate);
    rig.run("clip.import", {{"track", track}, {"path", rig.path(name + ".wav").string()}, {"at", barAt(bar)}});
}

struct Fixture {
    std::string lead;
    std::string gain;
};

// Lead plays through the test gain plugin, which freezes, and a live Utility a game lane turns; Pad sends to a bus;
// Echo plays a short burst at Calm's start, whose echo comes 0.75 seconds after Calm's end, past a silent stretch.
Fixture addFixture(const ExportRig& rig) {
    for (const auto& [name, bar, role] : {std::tuple{"Calm", 1, "loop"}, {"Fill", 3, "fill"}, {"Fight", 5, "loop"}}) {
        rig.run("marker.add", {{"at", barAt(bar)}, {"length", 3840}, {"name", name}, {"role", role}});
    }
    rig.run("part.addTrigger", {{"part", "Fight"}, {"event", "combat"}, {"from", "Calm"}, {"via", "Fill"}});
    rig.run("part.addTrigger", {{"part", "Calm"}, {"event", "peace"}, {"from", "Fight"}});
    rig.run("gameParam.add", {{"name", "danger"}, {"default", 0.25}});

    const std::string lead = rig.run("track.addAudio", {{"name", "Lead"}}).at("id");
    addClip(rig, lead, "calm", 1, sine(220, 0.8F));
    addClip(rig, lead, "fill", 3, sine(330, 0.8F));
    addClip(rig, lead, "fight", 5, sine(440, 0.8F));
    const std::string gain = rig.run("insert.add", {{"track", lead}, {"plugin", "org.emerick.test.gain"}}).at("id");
    rig.run("insert.setParam", {{"insert", gain}, {"param", "gain"}, {"value", 1.5}});
    const std::string utility = rig.run("insert.add", {{"track", lead}, {"type", "utility"}}).at("id");
    for (const auto& [at, db] : {std::pair{0.0, -6.0}, {1.0, 6.0}}) {
        rig.run("paramLane.addPoint",
                {{"track", lead}, {"gameParam", "danger"}, {"param", utility + ".gain"}, {"at", at}, {"value", db}});
    }
    rig.run("automation.addPoint", {{"track", lead}, {"tick", 0}, {"value", -3.0}});
    rig.run("automation.addPoint", {{"track", lead}, {"tick", 4 * 3840}, {"value", -9.0}});

    const std::string pad = rig.run("track.addAudio", {{"name", "Pad"}}).at("id");
    addClip(rig, pad, "pad", 1, sine(110, 0.3F));
    addClip(rig, pad, "padFight", 5, sine(165, 0.3F));
    const std::string bus = rig.run("track.addBus", {{"name", "Room"}}).at("id");
    rig.run("send.add", {{"track", pad}, {"bus", bus}, {"db", -6.0}});

    const std::string echo = rig.run("track.addAudio", {{"name", "Echo"}}).at("id");
    std::vector<float> burst = sine(220, 0.8F);
    burst.resize(kBarFrames / 8);
    addClip(rig, echo, "burst", 1, burst);
    rig.run("insert.add", {{"track", echo}, {"plugin", "org.emerick.test.echo"}});
    const std::string master = rig.run("insert.add", {{"track", "master"}, {"type", "utility"}}).at("id");
    rig.run("insert.setParam", {{"insert", master}, {"param", "gain"}, {"value", -4.0}});
    return {.lead = lead, .gain = gain};
}

struct Destroy {
    void operator()(EmerickPlayer* player) const { emerick_player_destroy(player); }
};
using PlayerHandle = std::unique_ptr<EmerickPlayer, Destroy>;

std::string textOf(const std::filesystem::path& path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

PlayerHandle loadedPlayer(const std::filesystem::path& folder) {
    std::string error(256, '\0');
    PlayerHandle player(emerick_player_create(textOf(folder / "manifest.json").c_str(), error.data(), error.size()));
    INFO(error.c_str());
    REQUIRE(player);
    for (std::size_t index = 0; index < emerick_player_audio_count(player.get()); ++index) {
        const char* name = emerick_player_audio_name(player.get(), index);
        const AudioData audio = readAudio(folder / name);
        const std::size_t frames = audio.channels.front().size();
        std::vector<float> interleaved(frames * audio.channels.size());
        for (std::size_t frame = 0; frame < frames; ++frame) {
            for (std::size_t channel = 0; channel < audio.channels.size(); ++channel) {
                interleaved[(frame * audio.channels.size()) + channel] = audio.channels[channel][frame];
            }
        }
        REQUIRE(emerick_player_set_audio(player.get(), name, interleaved.data(), frames,
                                         static_cast<int>(audio.channels.size()), audio.sampleRate) == 0);
    }
    return player;
}

struct Cue {
    core::Frames at = 0;
    std::string event;
    double danger = 0.0;
};

// Plays the cues as dynamic.simulate does: in chunks of blocks, one cue per block, each block ending at the next cue.
std::vector<float> play(EmerickPlayer* player, const std::vector<Cue>& cues, core::Frames frames) {
    std::vector<float> left;
    std::size_t next = 0;
    std::vector<float> block(static_cast<std::size_t>(kRenderBlock) * 2);
    for (core::Frames done = 0; done < frames; done += kChunk) {
        const core::Frames chunk = std::min(kChunk, frames - done);
        for (core::Frames offset = 0; offset < chunk;) {
            const core::Frames at = done + offset;
            if (next < cues.size() && cues[next].at <= at) {
                const Cue& cue = cues[next++];
                if (cue.event.empty()) {
                    REQUIRE(emerick_player_set_param(player, "danger", cue.danger) == 0);
                } else {
                    REQUIRE(emerick_player_event(player, cue.event.c_str()) >= 0);
                }
            }
            const core::Frames cueAt =
                next < cues.size() ? std::max(cues[next].at, at + 1) : std::numeric_limits<core::Frames>::max();
            const core::Frames length = std::clamp<core::Frames>(cueAt - at, 1, std::min(kRenderBlock, chunk - offset));
            REQUIRE(emerick_player_render(player, block.data(), static_cast<std::size_t>(length)) == 0);
            for (core::Frames frame = 0; frame < length; ++frame) {
                left.push_back(block[static_cast<std::size_t>(frame) * 2]);
            }
            offset += length;
        }
    }
    return left;
}

}  // namespace

TEST_CASE("the player plays an exported song as dynamic.simulate plays the project") {
    ExportRig rig;
    addFixture(rig);
    const std::filesystem::path folder = rig.path("export");
    const Json exported = rig.run("dynamic.export", {{"folder", folder.string()}});
    CHECK(exported.at("files") == 6);

    const std::filesystem::path simulated = rig.path("simulated.wav");
    constexpr double kSeconds = 12;
    rig.run(
        "dynamic.simulate",
        {{"path", simulated.string()},
         {"start", "Calm"},
         {"seconds", kSeconds},
         {"seed", 7},
         {"events", {{{"at", 1.0}, {"event", "combat"}}, {{"at", 7.0}, {"event", "peace"}}}},
         {"paramChanges",
          {{{"at", 0.5}, {"param", "danger"}, {"value", 0.75}}, {{"at", 5.5}, {"param", "danger"}, {"value", 0.1}}}}});
    const std::vector<float> expected = readAudio(simulated).channels.at(0);

    const PlayerHandle player = loadedPlayer(folder);
    emerick_player_set_seed(player.get(), 7);
    REQUIRE(emerick_player_play(player.get(), "Calm") == 0);
    const std::vector<Cue> cues{{.at = 24000, .event = {}, .danger = 0.75},
                                {.at = 48000, .event = "combat", .danger = 0},
                                {.at = 264000, .event = {}, .danger = 0.1},
                                {.at = 336000, .event = "peace", .danger = 0}};
    const std::vector<float> played = play(player.get(), cues, std::llround(kSeconds * kRate));

    // A 24-bit file is off by at most half a step, 2^-24, and libsndfile reads it back scaled by 2^23 / (2^23 - 1),
    // another 2^-23 of the sample, so each frozen sample is off by at most 3 * 2^-24 times its clip gain. Lead's clip
    // gain is 2 and its Utility raises it by up to 6 dB, Pad's error reaches the master directly and through the send,
    // and Echo's reaches it once, so the mix is off by at most 21 * 2^-24, and we allow as much again for float
    // rounding in the mix.
    constexpr float kTolerance = 42.0F / (1 << 24);
    REQUIRE(played.size() == expected.size());
    float worst = 0.0F;
    std::size_t worstAt = 0;
    for (std::size_t frame = 0; frame < played.size(); ++frame) {
        if (const float off = std::abs(played[frame] - expected[frame]); off > worst) {
            worst = off;
            worstAt = frame;
        }
    }
    INFO(std::format("off by {} at frame {}", worst, worstAt));
    CHECK(worst <= kTolerance);
}

TEST_CASE("dynamic.export refuses a game lane on an insert it freezes and names the lane") {
    ExportRig rig;
    const Fixture fixture = addFixture(rig);
    rig.run("paramLane.addPoint", {{"track", fixture.lead},
                                   {"gameParam", "danger"},
                                   {"param", fixture.gain + ".Gain"},
                                   {"at", 0.0},
                                   {"value", 1.0}});

    CHECK_THROWS_WITH(rig.run("dynamic.export", {{"folder", rig.path("export").string()}}),
                      Catch::Matchers::ContainsSubstring("the game lane " + fixture.gain + ".Gain on track Lead"));
}
