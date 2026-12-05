#pragma once

#include <filesystem>
#include <optional>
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
// and dsvariance name a linguistic encoder and the model it feeds. File names are relative to folder.
struct ModelConfig {
    std::filesystem::path folder;
    std::string phonemes;
    std::string languages;
    std::string acoustic;
    std::string vocoder;
    std::string linguistic;
    std::string duration;
    std::string pitch;
    std::string variance;
    std::vector<std::string> speakers;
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

// Throws SingError when folder has no dsconfig.yaml or it does not parse.
[[nodiscard]] ModelConfig readModelConfig(const std::filesystem::path& folder);
[[nodiscard]] VocoderConfig readVocoderConfig(const std::filesystem::path& folder);

// The ids of a phonemes.json, or of a phonemes.txt by line.
[[nodiscard]] PhonemeTokens readPhonemeTokens(const std::filesystem::path& file);
// The ids of a languages.json, or none without a file.
[[nodiscard]] PhonemeTokens readLanguageIds(const ModelConfig& config);
// The embedding of the config's first speaker, hiddenSize floats, or nothing for a single speaker model.
[[nodiscard]] std::optional<std::vector<float>> readSpeakerEmbedding(const ModelConfig& config);

}  // namespace emerick::vocal
