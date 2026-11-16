#include "emerick/drummer/device.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "emerick/engine/plugin.hpp"
#include "params.hpp"

using namespace emerick::engine;
using namespace emerick::drummer;

namespace {

constexpr double kRate = 48000.0;
constexpr emerick::core::Frames kBlock = 480;

std::vector<std::uint8_t> bytesOf(const std::string& text) { return {text.begin(), text.end()}; }

struct Rig {
    std::shared_ptr<Plugin> device;
    std::array<std::vector<float>, 2> channels{std::vector<float>(kBlock), std::vector<float>(kBlock)};
    std::array<float*, 2> mix{channels[0].data(), channels[1].data()};

    explicit Rig(const DeviceState& state = {}) {
        auto created = createClapPlugin(EMERICK_DRUMMER_CLAP, std::string{kDrummerPluginId});
        REQUIRE(created.has_value());
        device = *created;
        REQUIRE(device->loadState(bytesOf(saveDeviceState(state))));
        REQUIRE(device->activate(kRate, kBlock));
    }

    [[nodiscard]] DeviceState state() const {
        const auto saved = device->saveState();
        REQUIRE(saved.has_value());
        return *parseDeviceState(std::string{saved->begin(), saved->end()});
    }

    // What the device sends for the messages it gets in one block.
    std::vector<std::vector<std::uint8_t>> play(const std::vector<std::vector<std::uint8_t>>& messages) {
        for (const auto& bytes : messages) {
            device->queueMidi(bytes, 0);
        }
        device->processBlock(mix, kBlock, 0, {.playing = true, .beats = 0.0, .bpm = 120.0});
        std::vector<std::vector<std::uint8_t>> sent;
        for (const InstrumentMidi& message : device->producedMidi()) {
            sent.emplace_back(message.bytes.begin(), message.bytes.end());
        }
        return sent;
    }
};

}  // namespace

TEST_CASE("the device plays the performance it gets on its kit and channel") {
    Rig rig;
    const std::vector<std::vector<std::uint8_t>> kick{{0x99, 36, 100}, {0x89, 36, 0}};
    CHECK(rig.play(kick) == kick);
    rig.device->setParam(static_cast<std::uint32_t>(ParamId::Channel), 3.0);
    CHECK(rig.play(kick) == std::vector<std::vector<std::uint8_t>>{{0x92, 36, 100}, {0x82, 36, 0}});
}

TEST_CASE("the device plays a rimshot on the snare of a General MIDI kit") {
    Rig rig;
    CHECK(rig.play({{0x99, 40, 90}}) == std::vector<std::vector<std::uint8_t>>{{0x99, 38, 90}});
}

TEST_CASE("the device state keeps its kit and channel and restores them") {
    Rig rig;
    rig.device->setParam(static_cast<std::uint32_t>(ParamId::Channel), 2.0);
    const DeviceState state = rig.state();
    CHECK(state.channel == 2);
    const Rig restored(state);
    CHECK(restored.device->paramValue(static_cast<std::uint32_t>(ParamId::Channel)) == 2.0);
    CHECK(restored.device->paramText(static_cast<std::uint32_t>(ParamId::DrumMap), 0.0) == "General MIDI");
    CHECK(restored.state() == state);
}
