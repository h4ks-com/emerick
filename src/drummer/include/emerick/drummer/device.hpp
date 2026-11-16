#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/drum_map.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/region.hpp"

namespace emerick::drummer {

inline constexpr const char* kDrummerPluginId = "org.emerick.drummer";
inline constexpr std::string_view kLibraryFile = "drummer-library.bin";
inline constexpr std::uint32_t kMaxSeed = 999999;
// The host sends a drummer's performance to the Drummer device as General MIDI drum notes on this channel.
inline constexpr int kPerformanceChannel = 10;

enum class DrumMapPreset : std::uint8_t { GeneralMidi };

inline constexpr auto kDrumMapNames = std::to_array<std::string_view>({"General MIDI"});

// What the Drummer device saves: the kit it plays the performance on.
struct DeviceState {
    DrumMapPreset drumMap = DrumMapPreset::GeneralMidi;
    int channel = 10;
    bool operator==(const DeviceState&) const = default;
};

// The pattern library inside the Drummer's CLAP bundle, as its bundle path names it.
std::filesystem::path libraryInBundle(const std::filesystem::path& bundle);

std::string saveDeviceState(const DeviceState& state);
// Keys the text leaves out keep their defaults. Nullopt for text that is no JSON object.
std::optional<DeviceState> parseDeviceState(std::string_view text);

DrumMap drumMapFor(const DeviceState& state);

// The performance of the regions as the host sends it to the device.
std::vector<DrumNote> performanceNotes(std::span<const DrumEvent> events);

// The note the device plays for a performance note, or nullopt for a note that names no kit piece.
std::optional<std::uint8_t> mappedNote(const DeviceState& state, std::uint8_t performanceNote);

}  // namespace emerick::drummer
