#include "emerick/drummer/device.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/drummer/drum_map.hpp"
#include "emerick/drummer/kit.hpp"

namespace emerick::drummer {

namespace {

using Json = nlohmann::json;

constexpr int kMaxChannel = 16;

// General MIDI with the rimshot on its own note, so every kit piece but the ghost snare, which its velocity tells
// apart, reaches the device as a note of its own.
DrumMap performanceMap() {
    constexpr std::uint8_t kRimshotNote = 40;
    DrumMap map = generalMidiMap();
    map.channel = kPerformanceChannel;
    map.notes.at(index(KitPiece::SnareRim)) = kRimshotNote;
    return map;
}

}  // namespace

std::filesystem::path libraryInBundle(const std::filesystem::path& bundle) {
#ifdef __APPLE__
    return bundle / "Contents/Resources" / kLibraryFile;
#else
    return bundle.parent_path() / kLibraryFile;
#endif
}

std::string saveDeviceState(const DeviceState& state) {
    return Json{{"drumMap", kDrumMapNames.at(static_cast<std::size_t>(state.drumMap))}, {"channel", state.channel}}
        .dump();
}

std::optional<DeviceState> parseDeviceState(std::string_view text) {
    const Json json = Json::parse(text, nullptr, false);
    if (!json.is_object()) {
        return std::nullopt;
    }
    DeviceState state;
    if (const auto map = json.find("drumMap"); map != json.end() && map->is_string()) {
        const auto* const found = std::ranges::find(kDrumMapNames, map->get<std::string>());
        if (found != kDrumMapNames.end()) {
            state.drumMap = static_cast<DrumMapPreset>(found - kDrumMapNames.begin());
        }
    }
    if (const auto channel = json.find("channel"); channel != json.end() && channel->is_number_integer()) {
        state.channel = std::clamp(channel->get<int>(), 1, kMaxChannel);
    }
    return state;
}

DrumMap drumMapFor(const DeviceState& state) {
    DrumMap map = generalMidiMap();
    map.channel = state.channel;
    return map;
}

std::vector<DrumNote> performanceNotes(std::span<const DrumEvent> events) { return toNotes(events, performanceMap()); }

std::optional<std::uint8_t> mappedNote(const DeviceState& state, std::uint8_t performanceNote) {
    const DrumMap performance = performanceMap();
    const auto* const piece = std::ranges::find(performance.notes, std::optional{performanceNote});
    if (piece == performance.notes.end()) {
        return std::nullopt;
    }
    return noteFor(drumMapFor(state), static_cast<KitPiece>(piece - performance.notes.begin()));
}

}  // namespace emerick::drummer
