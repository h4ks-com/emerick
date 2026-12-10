#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "emerick/vocal/diffsinger_phonemizer.hpp"

namespace emerick::vocal {

// The mel spectrogram a model writes or a vocoder reads.
struct MelFormat {
    int sampleRate = 44100;
    int hopSize = 512;
    int melBins = 128;
    // "e" or "10", the base of the logarithm the mel values take.
    std::string melBase = "10";
    std::string melScale = "slaney";

    [[nodiscard]] double frameSeconds() const { return static_cast<double>(hopSize) / sampleRate; }
};

// One dsconfig.yaml of a voicebank: the root one names the acoustic model and its vocoder, those in dsdur, dspitch
// and dsvariance name a linguistic encoder and the model it feeds. File names are relative to folder and may climb out
// of it, but never out of bank, the folder of the whole voicebank (folder itself when bank is empty).
struct ModelConfig {
    std::filesystem::path folder;
    std::filesystem::path bank;
    std::string phonemes;
    std::string languages;
    std::string acoustic;
    std::string vocoder;
    std::string linguistic;
    std::string duration;
    std::string pitch;
    std::string variance;
    std::vector<std::string> speakers;
    // The names of the Expression fields its use_*_embed flags turn on.
    std::vector<std::string> expressionFields;
    // The semitones its augmentation_args.random_pitch_shifting.range lists, lowest then highest.
    std::array<double, 2> keyShiftRange{};
    int hiddenSize = 256;
    // Steps out of 1000, or from 0 to 1 for a model that takes sampling steps.
    double maxDepth = 0.0;
    MelFormat mel;
};

// The vocoder.yaml of an installed vocoder.
struct VocoderConfig {
    std::filesystem::path model;
    MelFormat mel;
};

// The file that relative names inside base, which must lie inside bank. Throws SingError for one that leads outside.
[[nodiscard]] std::filesystem::path pathInside(const std::filesystem::path& bank, const std::filesystem::path& base,
                                               const std::string& relative);
// The file that relative names in config, which must lie inside its bank.
[[nodiscard]] std::filesystem::path configFile(const ModelConfig& config, const std::string& relative);

// Throws SingError when folder has no dsconfig.yaml, it does not parse, or a file it names lies outside bank.
[[nodiscard]] ModelConfig readModelConfig(const std::filesystem::path& folder, const std::filesystem::path& bank);
[[nodiscard]] VocoderConfig readVocoderConfig(const std::filesystem::path& folder, const std::filesystem::path& bank);

// The ids of a phonemes.json, or of a phonemes.txt by line.
[[nodiscard]] PhonemeTokens readPhonemeTokens(const std::filesystem::path& file);
// The ids of a languages.json, or none without a file.
[[nodiscard]] PhonemeTokens readLanguageIds(const ModelConfig& config);
// The names of the config's speakers, the last part of each path it lists.
[[nodiscard]] std::vector<std::string> speakerNames(const ModelConfig& config);
// The dictionary file of a language in folder, or the one for every language when language is empty.
[[nodiscard]] std::filesystem::path dictionaryFile(const std::filesystem::path& folder, const std::string& language);
// The codes of the dsdict-<code>.yaml files in folder, sorted.
[[nodiscard]] std::vector<std::string> dictionaryLanguages(const std::filesystem::path& folder);
// The speaker a phrase sings as: asked, or for an empty name the first of the shared speakers, which every model
// agrees on whatever order it lists its own in.
[[nodiscard]] inline std::string resolvedSpeaker(const std::vector<std::string>& shared, const std::string& asked) {
    return asked.empty() && !shared.empty() ? shared.front() : asked;
}
// The speaker names every config that lists speakers has, in the order of the first.
[[nodiscard]] std::vector<std::string> sharedSpeakers(std::span<const ModelConfig* const> configs);
// The embedding of the named speaker, or of the first one for an empty name, hiddenSize floats, or nothing for a
// single speaker model. Throws SingError for a name the config lacks.
[[nodiscard]] std::optional<std::vector<float>> readSpeakerEmbedding(const ModelConfig& config,
                                                                     const std::string& speaker);

}  // namespace emerick::vocal
