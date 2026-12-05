#pragma once

#include <QString>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "emerick/app/registry.hpp"

namespace emerick::app {

enum class VoiceKind : std::uint8_t { Utau, DiffSinger };

// The name of each VoiceKind in voice.list, which is also its tag in OpenUtau's index.
inline constexpr std::array<std::string_view, 2> kVoiceKindNames{"utau", "diffsinger"};

// Every field has a default so designated initializers can skip it. NOLINTBEGIN(readability-redundant-member-init)

// A singing voicebank in a folder: DiffSinger when it holds dsconfig.yaml, UTAU when it or a subbank holds oto.ini.
// terms is its readme, which carries the terms of use voicebank authors set.
struct Voice {
    VoiceKind kind = VoiceKind::Utau;
    std::string id = {};
    std::string name = {};
    std::string author = {};
    std::string image = {};
    std::string terms = {};
    std::filesystem::path folder = {};
};

// NOLINTEND(readability-redundant-member-init)

// EMERICK_VOICE_DIR, else the voices folder of a --profile run, else the user's app data folder.
std::filesystem::path voiceFolder(const QString& profileFolder);

// The voice in folder, named by the folder, or nothing when folder holds no voicebank.
std::optional<Voice> readVoice(const std::filesystem::path& folder);

// The folder of the voicebank inside an extracted zip or a copied folder, stepping into the folders that wrap it.
std::filesystem::path findVoiceRoot(const std::filesystem::path& folder);

// Extracts the .zip or copies the folder at source, leaving out its symlinks, into the empty folder staging and
// returns the voicebank found in it, or throws AppError when it holds none. An extraction stops once stop is set.
Voice stageVoice(const std::filesystem::path& source, const std::filesystem::path& staging,
                 const std::atomic<bool>& stop);

// A folder name for a voice called name, which keeps its letters and digits, Japanese ones too.
std::string voiceId(const std::string& name);

Json voiceJson(const Voice& voice);

}  // namespace emerick::app
