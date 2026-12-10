#include "diffsinger_config.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <nlohmann/json.hpp>
#include <ranges>
#include <sstream>
#include <string_view>
#include <system_error>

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

constexpr std::string_view kDictionaryName = "dsdict";
constexpr std::string_view kDictionarySuffix = ".yaml";

// The use_<name>_embed flags of an acoustic config, and the expression field each one makes the voice take.
constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kEmbedFlags{{
    {"use_key_shift_embed", "gender"},
    {"use_speed_embed", "velocity"},
    {"use_energy_embed", "energy"},
    {"use_breathiness_embed", "breathiness"},
    {"use_voicing_embed", "voicing"},
    {"use_tension_embed", "tension"},
}};

// The semitones augmentation_args.random_pitch_shifting.range lists, lowest then highest, or zeros without them.
std::array<double, 2> keyShiftRangeAt(ryml::ConstNodeRef root) {
    const std::vector<std::string> values =
        scalarsAt(childAt(childAt(root, "augmentation_args"), "random_pitch_shifting"), "range");
    std::array<double, 2> range{};
    for (std::size_t index = 0; index < range.size() && index < values.size(); ++index) {
        c4::atod(ryml::csubstr(values[index].data(), values[index].size()), &range[index]);
    }
    return range;
}

// A model can only turn gender by the semitones it was trained to shift, so a bank without that range takes none.
std::vector<std::string> expressionFieldsAt(ryml::ConstNodeRef map, const std::array<double, 2>& keyShiftRange) {
    std::vector<std::string> fields;
    for (const auto& [flag, name] : kEmbedFlags) {
        const bool shifts = keyShiftRange[0] != 0.0 || keyShiftRange[1] != 0.0;
        if (scalarAt(map, flag) == "true" && (name != "gender" || shifts)) {
            fields.emplace_back(name);
        }
    }
    return fields;
}

MelFormat melFormatAt(ryml::ConstNodeRef map, const std::string& defaultBase) {
    return {.sampleRate = integerAt(map, "sample_rate", 44100),
            .hopSize = integerAt(map, "hop_size", 512),
            .melBins = integerAt(map, "num_mel_bins", 128),
            .melBase = scalarAt(map, "mel_base").value_or(defaultBase),
            .melScale = scalarAt(map, "mel_scale").value_or("slaney")};
}

}  // namespace

std::filesystem::path pathInside(const std::filesystem::path& bank, const std::filesystem::path& base,
                                 const std::string& relative) {
    std::error_code unreadable;
    const std::filesystem::path file = std::filesystem::weakly_canonical(base / relative, unreadable);
    const std::filesystem::path root = std::filesystem::weakly_canonical(bank, unreadable);
    const std::filesystem::path inside = file.lexically_relative(root);
    if (inside.empty() || *inside.begin() == "..") {
        throw SingError(relative + " in " + base.string() + " leads outside the voice folder " + bank.string());
    }
    std::filesystem::path step = root;
    for (const std::filesystem::path& part : inside) {
        step /= part;
        if (std::filesystem::is_symlink(step, unreadable)) {
            throw SingError(relative + " in " + base.string() + " follows a link to a file that is missing");
        }
    }
    return base / relative;
}

std::filesystem::path configFile(const ModelConfig& config, const std::string& relative) {
    return pathInside(config.bank.empty() ? config.folder : config.bank, config.folder, relative);
}

ModelConfig readModelConfig(const std::filesystem::path& folder, const std::filesystem::path& bank) {
    const std::filesystem::path file = folder / "dsconfig.yaml";
    std::string yaml = readFile(file);
    const ryml::Tree tree = parseYaml(yaml, file.string());
    const ryml::ConstNodeRef root = tree.crootref();
    const std::array<double, 2> keyShiftRange = keyShiftRangeAt(root);
    ModelConfig config{.folder = folder,
                       .bank = bank,
                       .phonemes = scalarAt(root, "phonemes").value_or("phonemes.txt"),
                       .languages = scalarAt(root, "languages").value_or(""),
                       .acoustic = scalarAt(root, "acoustic").value_or(""),
                       .vocoder = scalarAt(root, "vocoder").value_or(""),
                       .linguistic = scalarAt(root, "linguistic").value_or(""),
                       .duration = scalarAt(root, "dur").value_or(""),
                       .pitch = scalarAt(root, "pitch").value_or(""),
                       .variance = scalarAt(root, "variance").value_or(""),
                       .speakers = scalarsAt(root, "speakers"),
                       .expressionFields = expressionFieldsAt(root, keyShiftRange),
                       .keyShiftRange = keyShiftRange,
                       .hiddenSize = integerAt(root, "hidden_size", 256),
                       .maxDepth = numberAt(root, "max_depth", 0.0),
                       .mel = melFormatAt(root, "10")};
    for (const std::string& name : {config.phonemes, config.languages, config.acoustic, config.linguistic,
                                    config.duration, config.pitch, config.variance}) {
        if (!name.empty()) {
            static_cast<void>(configFile(config, name));
        }
    }
    for (const std::string& speaker : config.speakers) {
        static_cast<void>(configFile(config, speaker + ".emb"));
    }
    return config;
}

VocoderConfig readVocoderConfig(const std::filesystem::path& folder, const std::filesystem::path& bank) {
    const std::filesystem::path file = folder / "vocoder.yaml";
    std::string yaml = readFile(file);
    const ryml::Tree tree = parseYaml(yaml, file.string());
    const ryml::ConstNodeRef root = tree.crootref();
    return {.model = pathInside(bank, folder, scalarAt(root, "model").value_or("model.onnx")),
            .mel = melFormatAt(root, "10")};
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
    return readPhonemeTokens(configFile(config, config.languages));
}

std::vector<std::string> speakerNames(const ModelConfig& config) {
    return config.speakers | std::views::transform([](const std::string& speaker) {
               return std::filesystem::path(speaker).filename().string();
           }) |
           std::ranges::to<std::vector>();
}

std::filesystem::path dictionaryFile(const std::filesystem::path& folder, const std::string& language) {
    return folder / (language.empty() ? std::string{kDictionaryName} + std::string{kDictionarySuffix}
                                      : std::string{kDictionaryName} + "-" + language + std::string{kDictionarySuffix});
}

std::vector<std::string> dictionaryLanguages(const std::filesystem::path& folder) {
    const std::string prefix = std::string{kDictionaryName} + "-";
    std::vector<std::string> codes;
    std::error_code unreadable;
    for (const auto& entry : std::filesystem::directory_iterator(folder, unreadable)) {
        const std::string name = entry.path().filename().string();
        if (name.size() > prefix.size() + kDictionarySuffix.size() && name.starts_with(prefix) &&
            name.ends_with(kDictionarySuffix)) {
            codes.push_back(name.substr(prefix.size(), name.size() - prefix.size() - kDictionarySuffix.size()));
        }
    }
    std::ranges::sort(codes);
    return codes;
}

std::vector<std::string> sharedSpeakers(std::span<const ModelConfig* const> configs) {
    std::vector<std::string> shared;
    bool first = true;
    for (const ModelConfig* config : configs) {
        if (config->speakers.empty()) {
            continue;
        }
        std::vector<std::string> names = speakerNames(*config);
        if (first) {
            shared = std::move(names);
            first = false;
        } else {
            std::erase_if(shared, [&](const std::string& name) { return !std::ranges::contains(names, name); });
        }
    }
    return shared;
}

std::optional<std::vector<float>> readSpeakerEmbedding(const ModelConfig& config, const std::string& speaker) {
    if (config.speakers.empty()) {
        return std::nullopt;
    }
    const std::vector<std::string> names = speakerNames(config);
    const auto found = speaker.empty() ? names.begin() : std::ranges::find(names, speaker);
    if (found == names.end()) {
        throw SingError(config.folder.string() + " has no speaker " + speaker);
    }
    const std::filesystem::path file =
        configFile(config, config.speakers[static_cast<std::size_t>(found - names.begin())] + ".emb");
    const std::string bytes = readFile(file);
    std::vector<float> embedding(static_cast<std::size_t>(config.hiddenSize));
    if (bytes.size() < embedding.size() * sizeof(float)) {
        throw SingError(file.string() + " holds fewer than " + std::to_string(config.hiddenSize) + " values");
    }
    std::memcpy(embedding.data(), bytes.data(), embedding.size() * sizeof(float));
    return embedding;
}

}  // namespace emerick::vocal
