#pragma once

#include <QString>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/app/registry.hpp"

namespace emerick::app {

enum class VoiceKind : std::uint8_t { Utau, DiffSinger };

// The name of each VoiceKind in voice.list, which is also its tag in OpenUtau's index.
inline constexpr std::array<std::string_view, 2> kVoiceKindNames{"utau", "diffsinger"};

// Every field has a default so designated initializers can skip it. NOLINTBEGIN(readability-redundant-member-init)

// A singing voicebank in a folder: DiffSinger when it holds dsconfig.yaml, UTAU when it or a subbank holds oto.ini.
// folder is where its dsconfig.yaml or oto.ini sits and bank is the whole installed tree, which holds folder and the
// files the configs in it name, so the two differ for a bank that keeps its configs in a subfolder.
// terms is its readme, which carries the terms of use voicebank authors set. vocoder is the vocoder a DiffSinger
// voice's dsconfig.yaml names, which it sings through unless it holds its own in dsvocoder.
struct Voice {
    VoiceKind kind = VoiceKind::Utau;
    std::string id = {};
    std::string name = {};
    std::string author = {};
    std::string image = {};
    std::string terms = {};
    std::filesystem::path folder = {};
    std::filesystem::path bank = {};
    std::string vocoder = {};
};

// A vocoder Emerick can download for DiffSinger voices: an OpenUtau dependency package (.oudep), which is a zip of
// vocoder.yaml and its model.
struct VocoderDownload {
    std::string name = {};
    std::string url = {};
    std::string sha256 = {};
    std::string terms = {};
};

// NOLINTEND(readability-redundant-member-init)

// The OpenVPI community vocoders that DiffSinger voicebanks name.
std::vector<VocoderDownload> communityVocoders();

// The folder of installed vocoders inside the voices folder, where each sits in a folder named like the vocoder.
std::filesystem::path vocoderFolder(const std::filesystem::path& voicesFolder);

// Whether voice sings without a vocoder to install: it is no DiffSinger voice, it holds its own vocoder, or the one
// it names sits in vocoders.
bool hasVocoder(const Voice& voice, const std::filesystem::path& vocoders);

// The folder of the vocoder inside an extracted .oudep, stepping into the folders that wrap it, or AppError.
std::filesystem::path findVocoderRoot(const std::filesystem::path& folder);

// EMERICK_VOICE_DIR, else the voices folder of a --profile run, else the user's app data folder.
std::filesystem::path voiceFolder(const QString& profileFolder);

// The folders in bank that hold a voicebank: bank itself when it holds dsconfig.yaml or oto.ini, else every folder
// within two levels of bank that holds a dsconfig.yaml, where we do not look below such a folder.
std::vector<std::filesystem::path> voiceRoots(const std::filesystem::path& bank);

// The voice in bank, named by the folder, or nothing when bank holds no voicebank or several.
std::optional<Voice> readVoice(const std::filesystem::path& bank);

// Whether both folders hold the same files at the same paths with the same bytes.
bool sameFiles(const std::filesystem::path& first, const std::filesystem::path& second);

// The folder of the voicebank inside an extracted zip or a copied folder, stepping into the folders that wrap it.
std::filesystem::path findVoiceRoot(const std::filesystem::path& folder);

// Extracts the .zip or copies the folder at source, leaving out its symlinks, into the empty folder staging and
// returns the voicebank found in it, or throws AppError when it holds none or several. The voicebank keeps its whole
// tree, so a bank with its configs in a subfolder keeps the files beside it. An extraction stops once stop is set.
Voice stageVoice(const std::filesystem::path& source, const std::filesystem::path& staging,
                 const std::atomic<bool>& stop);

// A folder name for a voice called name, which keeps its letters and digits, Japanese ones too.
std::string voiceId(const std::string& name);

Json voiceJson(const Voice& voice);

}  // namespace emerick::app
