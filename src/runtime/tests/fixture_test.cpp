#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include "emerick/engine/song.hpp"
#include "player_rig.hpp"

namespace emerick::engine {

namespace {

using namespace test;

namespace fs = std::filesystem;

constexpr double kFixtureRate = 8000.0;
constexpr std::size_t kQuantum = 128;
constexpr std::size_t kQuantaBeforeEvent = 32;
constexpr std::size_t kQuantaAfterEvent = 96;
constexpr std::uint64_t kSeed = 7;
constexpr std::uint64_t kOtherSeed = 8;
constexpr double kDanger = 0.75;
constexpr float kTolerance = 1e-6F;

// The bindings' tests build the same square waves from scenario.json, which a 16-bit FLAC holds exactly.
struct Wave {
    const char* file;
    Frames frames;
    float level;
    Frames period;
};
constexpr Frames kFixtureBarFrames = 8000;
constexpr std::array kWaves{Wave{.file = "calm.flac", .frames = kFixtureBarFrames + kTail, .level = 0.5F, .period = 64},
                            Wave{.file = "fight.flac", .frames = kFixtureBarFrames, .level = 0.25F, .period = 40},
                            Wave{.file = "ember.flac", .frames = kFixtureBarFrames, .level = 0.125F, .period = 24}};

float largestDifference(const std::vector<float>& first, const std::vector<float>& second) {
    float largest = 0.0F;
    for (std::size_t sample = 0; sample < first.size(); ++sample) {
        largest = std::max(largest, std::abs(first[sample] - second[sample]));
    }
    return largest;
}

std::vector<float> square(const Wave& wave) {
    std::vector<float> samples(static_cast<std::size_t>(wave.frames));
    for (std::size_t frame = 0; frame < samples.size(); ++frame) {
        samples[frame] = (static_cast<Frames>(frame) % wave.period) < wave.period / 2 ? wave.level : -wave.level;
    }
    return samples;
}

// Calm and Fight as in the rig, and Fight ends on a draw between Calm and Ember, which only the seed decides.
Song fixtureSong() {
    Song song = twoParts(kFixtureRate);
    song.params = {{.id = "danger", .name = "Danger", .minimum = 0, .maximum = 1, .defaultValue = 0}};
    Track& music = song.tracks.front().track;
    music.audioClips.push_back({.path = "ember.flac", .start = 2 * kBar, .length = kBar});
    music.gameLanes = {{.target = AutomationTarget::gain,
                        .gameParam = "danger",
                        .points = {{.at = 0.0, .value = 1.0F}, {.at = 1.0, .value = 0.5F}}}};
    song.parts[1].follows = {{.to = "calm", .chance = 1, .via = std::nullopt},
                             {.to = "ember", .chance = 1, .via = std::nullopt}};
    song.parts.push_back(
        {.id = "ember", .name = "Ember", .role = "loop", .range = {.start = 2 * kBar, .end = 3 * kBar}});
    return song;
}

std::string scenarioJson() {
    std::string audio;
    for (const Wave& wave : kWaves) {
        audio += std::format("{}\n    {{\"file\": \"{}\", \"frames\": {}, \"level\": {}, \"period\": {}}}",
                             audio.empty() ? "" : ",", wave.file, wave.frames, wave.level, wave.period);
    }
    return std::format(
        "{{\n  \"seed\": {},\n  \"otherSeed\": {},\n  \"param\": \"danger\",\n  \"value\": {},\n  \"part\": \"calm\",\n"
        "  \"event\": \"danger\",\n  \"quantum\": {},\n  \"quantaBeforeEvent\": {},\n  \"quantaAfterEvent\": {},\n"
        "  \"audio\": [{}\n  ]\n}}\n",
        kSeed, kOtherSeed, kDanger, kQuantum, kQuantaBeforeEvent, kQuantaAfterEvent, audio);
}

void renderQuanta(EmerickPlayer* player, std::vector<float>& out, std::size_t quanta) {
    for (std::size_t quantum = 0; quantum < quanta; ++quantum) {
        const std::vector<float> block = rendered(player, static_cast<Frames>(kQuantum));
        out.insert(out.end(), block.begin(), block.end());
    }
}

std::vector<float> nativeRender(const std::string& manifest, std::uint64_t seed) {
    const PlayerHandle player = createdFromManifest(manifest);
    for (const Wave& wave : kWaves) {
        give(player.get(), wave.file, square(wave));
    }
    emerick_player_set_seed(player.get(), seed);
    REQUIRE(emerick_player_set_param(player.get(), "danger", kDanger) == 0);
    REQUIRE(emerick_player_play(player.get(), "calm") == 0);
    std::vector<float> out;
    renderQuanta(player.get(), out, kQuantaBeforeEvent);
    REQUIRE(emerick_player_event(player.get(), "danger") == 1);
    renderQuanta(player.get(), out, kQuantaAfterEvent);
    return out;
}

std::string readText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Little-endian IEEE 754 singles, the layout the binding tests read.
std::string floatBytes(std::span<const float> floats) {
    std::string bytes;
    for (const float sample : floats) {
        const auto bits = std::bit_cast<std::uint32_t>(sample);
        for (int byte = 0; byte < 4; ++byte) {
            bytes.push_back(static_cast<char>((bits >> (8 * byte)) & 0xFFU));
        }
    }
    return bytes;
}

std::vector<float> floatsOf(const std::string& bytes) {
    std::vector<float> floats(bytes.size() / 4);
    for (std::size_t index = 0; index < floats.size(); ++index) {
        std::uint32_t bits = 0;
        for (std::size_t byte = 0; byte < 4; ++byte) {
            bits |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[(index * 4) + byte])) << (8 * byte);
        }
        floats[index] = std::bit_cast<float>(bits);
    }
    return floats;
}

}  // namespace

// Setting EMERICK_UPDATE_FIXTURE writes the manifest, the scenario and the render the binding tests read, and the test
// then passes.
TEST_CASE("the binding fixture holds the manifest, the scenario and the native render of the song") {
    const fs::path folder = EMERICK_RUNTIME_FIXTURE_DIR;
    const std::string manifest = songJson(fixtureSong()) + "\n";
    const std::vector<float> rendered = nativeRender(manifest, kSeed);
    const std::vector<float> other = nativeRender(manifest, kOtherSeed);
    CHECK(std::ranges::any_of(rendered, [](float sample) { return sample != 0.0F; }));
    REQUIRE(other.size() == rendered.size());
    CHECK(largestDifference(rendered, other) > 0.01F);

    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    if (std::getenv("EMERICK_UPDATE_FIXTURE") != nullptr) {
        fs::create_directories(folder);
        std::ofstream(folder / "manifest.json") << manifest;
        std::ofstream(folder / "scenario.json") << scenarioJson();
        std::ofstream(folder / "render.f32", std::ios::binary) << floatBytes(rendered);
        return;
    }
    CHECK(readText(folder / "manifest.json") == manifest);
    CHECK(readText(folder / "scenario.json") == scenarioJson());
    const std::vector<float> expected = floatsOf(readText(folder / "render.f32"));
    REQUIRE(expected.size() == rendered.size());
    for (std::size_t sample = 0; sample < rendered.size(); ++sample) {
        REQUIRE(std::abs(rendered[sample] - expected[sample]) <= kTolerance);
    }
}

}  // namespace emerick::engine
