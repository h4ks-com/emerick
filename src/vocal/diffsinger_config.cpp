#include "diffsinger_config.hpp"

#include <cstring>
#include <nlohmann/json.hpp>
#include <sstream>

#include "emerick/vocal/singer.hpp"
#include "yaml_reading.hpp"

namespace emerick::vocal {

namespace {

double numberAt(ryml::ConstNodeRef map, std::string_view key, double fallback) {
    const std::optional<std::string> value = scalarAt(map, key);
    double number = fallback;
    return value && c4::atod(ryml::csubstr(value->data(), value->size()), &number) ? number : fallback;
}

int integerAt(ryml::ConstNodeRef map, std::string_view key, int fallback) {
    const std::optional<std::string> value = scalarAt(map, key);
    int number = fallback;
    return value && c4::atoi(ryml::csubstr(value->data(), value->size()), &number) ? number : fallback;
}

MelFormat melFormatAt(ryml::ConstNodeRef map, const std::string& defaultBase) {
    return {.sampleRate = integerAt(map, "sample_rate", 44100),
            .hopSize = integerAt(map, "hop_size", 512),
            .melBins = integerAt(map, "num_mel_bins", 128),
            .melBase = scalarAt(map, "mel_base").value_or(defaultBase),
            .melScale = scalarAt(map, "mel_scale").value_or("slaney")};
}

}  // namespace

ModelConfig readModelConfig(const std::filesystem::path& folder) {
    const std::filesystem::path file = folder / "dsconfig.yaml";
    std::string yaml = readFile(file);
    const ryml::Tree tree = parseYaml(yaml, file.string());
    const ryml::ConstNodeRef root = tree.crootref();
    return {.folder = folder,
            .phonemes = scalarAt(root, "phonemes").value_or("phonemes.txt"),
            .languages = scalarAt(root, "languages").value_or(""),
            .acoustic = scalarAt(root, "acoustic").value_or(""),
            .vocoder = scalarAt(root, "vocoder").value_or(""),
            .linguistic = scalarAt(root, "linguistic").value_or(""),
            .duration = scalarAt(root, "dur").value_or(""),
            .pitch = scalarAt(root, "pitch").value_or(""),
            .variance = scalarAt(root, "variance").value_or(""),
            .speakers = scalarsAt(root, "speakers"),
            .hiddenSize = integerAt(root, "hidden_size", 256),
            .maxDepth = numberAt(root, "max_depth", 0.0),
            .mel = melFormatAt(root, "10")};
}

VocoderConfig readVocoderConfig(const std::filesystem::path& folder) {
    const std::filesystem::path file = folder / "vocoder.yaml";
    std::string yaml = readFile(file);
    const ryml::Tree tree = parseYaml(yaml, file.string());
    const ryml::ConstNodeRef root = tree.crootref();
    return {.model = folder / scalarAt(root, "model").value_or("model.onnx"), .mel = melFormatAt(root, "10")};
}

PhonemeTokens readPhonemeTokens(const std::filesystem::path& file) {
    const std::string text = readFile(file);
    PhonemeTokens tokens;
    if (file.extension() == ".json") {
        const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
        if (!json.is_object()) {
            throw SingError(file.string() + " is no JSON object of phoneme ids");
        }
        for (const auto& [phoneme, id] : json.items()) {
            if (id.is_number_integer()) {
                tokens.emplace(phoneme, id.get<std::int64_t>());
            }
        }
        return tokens;
    }
    std::istringstream lines(text);
    std::int64_t id = 0;
    for (std::string line; std::getline(lines, line); ++id) {
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        tokens.emplace(line, id);
    }
    return tokens;
}

PhonemeTokens readLanguageIds(const ModelConfig& config) {
    if (config.languages.empty()) {
        return {};
    }
    return readPhonemeTokens(config.folder / config.languages);
}

std::optional<std::vector<float>> readSpeakerEmbedding(const ModelConfig& config) {
    if (config.speakers.empty()) {
        return std::nullopt;
    }
    const std::filesystem::path file = config.folder / (config.speakers.front() + ".emb");
    const std::string bytes = readFile(file);
    std::vector<float> embedding(static_cast<std::size_t>(config.hiddenSize));
    if (bytes.size() < embedding.size() * sizeof(float)) {
        throw SingError(file.string() + " holds fewer than " + std::to_string(config.hiddenSize) + " values");
    }
    std::memcpy(embedding.data(), bytes.data(), embedding.size() * sizeof(float));
    return embedding;
}

}  // namespace emerick::vocal
