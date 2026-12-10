#include <algorithm>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "emerick/engine/song.hpp"
#include "emerick/player.h"

namespace emerick::engine {

namespace {

namespace fs = std::filesystem;

constexpr double kRate = 8000.0;
constexpr Ticks kBar = 4 * core::kTicksPerQuarter;
constexpr std::size_t kBarFrames = 8000;
constexpr std::size_t kTail = 1000;
constexpr std::size_t kQuantum = 128;
constexpr std::size_t kBeforeEvent = 32;
constexpr std::size_t kAfterEvent = 96;
constexpr std::uint64_t kSeed = 7;
constexpr double kDanger = 0.75;

// The bindings' tests build the same square waves, which a 16-bit FLAC holds exactly.
std::vector<float> square(std::size_t frames, float level, std::size_t period) {
    std::vector<float> samples(frames);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        samples[frame] = (frame % period) < period / 2 ? level : -level;
    }
    return samples;
}

Song fixtureSong() {
    Track music{.id = "music", .kind = TrackKind::audio};
    music.audioClips = {{.path = "calm.flac", .start = 0, .length = kBar, .tail = kTail},
                        {.path = "fight.flac", .start = kBar, .length = kBar}};
    music.gameLanes = {{.target = AutomationTarget::gain,
                        .gameParam = "danger",
                        .points = {{.at = 0.0, .value = 1.0F}, {.at = 1.0, .value = 0.5F}}}};
    return {.sampleRate = kRate,
            .tempo = {.bpm = 240.0, .meter = {}},
            .parts = {{.id = "calm", .name = "Calm", .role = "loop", .range = {.start = 0, .end = kBar}},
                      {.id = "fight",
                       .name = "Fight",
                       .role = "loop",
                       .range = {.start = kBar, .end = 2 * kBar},
                       .triggers = {{.event = "danger", .from = std::nullopt, .when = PartSync::bar}}}},
            .params = {{.id = "danger", .name = "Danger", .minimum = 0, .maximum = 1, .defaultValue = 0}},
            .tracks = {{.name = "Music", .toMaster = true, .track = music}}};
}

struct Destroy {
    void operator()(EmerickPlayer* player) const { emerick_player_destroy(player); }
};

void give(EmerickPlayer* player, const char* name, const std::vector<float>& samples) {
    REQUIRE(emerick_player_set_audio(player, name, samples.data(), samples.size(), 1, kRate) == 0);
}

void renderQuanta(EmerickPlayer* player, std::vector<float>& out, std::size_t quanta) {
    for (std::size_t quantum = 0; quantum < quanta; ++quantum) {
        const std::size_t at = out.size();
        out.resize(at + (kQuantum * 2));
        REQUIRE(emerick_player_render(player, out.data() + at, kQuantum) == 0);
    }
}

std::vector<float> nativeRender(const std::string& manifest) {
    std::string error(256, '\0');
    const std::unique_ptr<EmerickPlayer, Destroy> player(
        emerick_player_create(manifest.c_str(), error.data(), error.size()));
    INFO(error.c_str());
    REQUIRE(player);
    give(player.get(), "calm.flac", square(kBarFrames + kTail, 0.5F, 64));
    give(player.get(), "fight.flac", square(kBarFrames, 0.25F, 40));
    emerick_player_set_seed(player.get(), kSeed);
    REQUIRE(emerick_player_set_param(player.get(), "danger", kDanger) == 0);
    REQUIRE(emerick_player_play(player.get(), "calm") == 0);
    std::vector<float> out;
    renderQuanta(player.get(), out, kBeforeEvent);
    REQUIRE(emerick_player_event(player.get(), "danger") == 1);
    renderQuanta(player.get(), out, kAfterEvent);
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

// Setting EMERICK_UPDATE_FIXTURE writes the manifest and the render the binding tests read, and the test then passes.
TEST_CASE("the binding fixture holds the manifest and the native render of the song") {
    const fs::path folder = EMERICK_RUNTIME_FIXTURE_DIR;
    const std::string manifest = songJson(fixtureSong());
    const std::vector<float> rendered = nativeRender(manifest);
    CHECK(std::ranges::any_of(rendered, [](float sample) { return sample != 0.0F; }));

    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    if (std::getenv("EMERICK_UPDATE_FIXTURE") != nullptr) {
        fs::create_directories(folder);
        std::ofstream(folder / "manifest.json") << manifest;
        std::ofstream(folder / "render.f32", std::ios::binary) << floatBytes(rendered);
        return;
    }
    CHECK(readText(folder / "manifest.json") == manifest);
    const std::vector<float> expected = floatsOf(readText(folder / "render.f32"));
    REQUIRE(expected.size() == rendered.size());
    for (std::size_t sample = 0; sample < rendered.size(); ++sample) {
        REQUIRE(std::abs(rendered[sample] - expected[sample]) <= 1e-6F);
    }
}

}  // namespace emerick::engine
