#include "render_cache.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/model/json.hpp"
#include "emerick/vocal/resample.hpp"

namespace emerick::vocal {

namespace {

using app::Json;

// Files a voicebank keeps its settings in, which we read whole since an edit can keep their size.
constexpr std::array<std::string_view, 6> kSettingsExtensions{".ini", ".txt", ".map", ".yaml", ".yml", ".json"};

Json phraseJson(const Phrase& phrase) {
    Json notes = Json::array();
    for (const SungNote& note : phrase.notes) {
        notes.push_back({{"start", note.start},
                         {"length", note.length},
                         {"pitch", note.pitch},
                         {"lyric", note.lyric},
                         {"phonemes", note.phonemes}});
    }
    return {{"notes", notes},
            {"length", phrase.length},
            {"pitchOffset", phrase.pitchOffset},
            {"language", phrase.language},
            {"speaker", phrase.speaker},
            {"expression", expressionJson(phrase.expression, false)},
            {"sampleRate", phrase.sampleRate}};
}

std::string lowerCase(std::string text) {
    std::ranges::transform(text, text.begin(),
                           [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
    return text;
}

std::filesystem::path sidecarFile(const std::filesystem::path& folder, const std::string& key) {
    return folder / (key + ".json");
}

void replace(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code failed;
    std::filesystem::rename(from, to, failed);
    if (failed) {
        throw app::AppError("cannot keep the vocal render " + to.string() + ": " + failed.message());
    }
}

}  // namespace

std::string folderStamp(const std::vector<std::filesystem::path>& folders) {
    std::vector<std::pair<std::string, std::filesystem::path>> files;
    for (const std::filesystem::path& folder : folders) {
        std::error_code failed;
        for (auto file = std::filesystem::recursive_directory_iterator(folder, failed);
             !failed && file != std::filesystem::recursive_directory_iterator(); file.increment(failed)) {
            std::error_code unreadable;
            if (file->path().filename().string().starts_with('.')) {
                file.disable_recursion_pending();
            } else if (file->is_regular_file(unreadable)) {
                files.emplace_back(file->path().lexically_relative(folder).generic_string(), file->path());
            }
        }
    }
    std::ranges::sort(files);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto& [name, file] : files) {
        std::error_code unreadable;
        hash.addData(QByteArray::fromStdString(name + "\n" +
                                               std::to_string(std::filesystem::file_size(file, unreadable)) + "\n"));
        if (std::ranges::contains(kSettingsExtensions, lowerCase(file.extension().string()))) {
            std::ifstream text(file, std::ios::binary);
            hash.addData(QByteArray::fromStdString(std::string(std::istreambuf_iterator<char>(text), {})));
        }
    }
    return hash.result().toHex().toStdString();
}

std::string renderKey(std::string_view voice, std::string_view version, const Phrase& phrase) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const std::string_view part : {voice, version}) {
        hash.addData(QByteArrayView(part.data(), static_cast<qsizetype>(part.size())));
        hash.addData(QByteArrayView("\n"));
    }
    hash.addData(QByteArray::fromStdString(phraseJson(phrase).dump()));
    return hash.result().toHex().toStdString();
}

std::filesystem::path renderFile(const std::filesystem::path& folder, const std::string& key) {
    return folder / (key + ".wav");
}

void storeRender(const std::filesystem::path& folder, const std::string& key, const SungPhrase& sung, int sampleRate) {
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    if (failed) {
        throw app::AppError("cannot create the vocal cache folder " + folder.string() + ": " + failed.message());
    }
    Json phonemes = Json::array();
    for (const PhonemeTiming& timing : sung.phonemes) {
        phonemes.push_back({{"phoneme", timing.phoneme}, {"start", timing.start}, {"length", timing.length}});
    }
    try {
        model::writeJsonFile(Json{{"pitch", sung.pitch}, {"phonemes", phonemes}, {"notices", sung.notices}},
                             sidecarFile(folder, key));
    } catch (const std::runtime_error& error) {
        throw app::AppError(error.what());
    }
    const std::filesystem::path partialAudio = folder / (key + ".part.wav");
    app::writeWav(partialAudio, {resampled(sung.samples, sung.sampleRate, sampleRate)}, sampleRate);
    replace(partialAudio, renderFile(folder, key));
}

std::optional<RenderDetails> renderDetails(const std::filesystem::path& folder, const std::string& key) {
    std::ifstream file(sidecarFile(folder, key));
    const Json json = Json::parse(file, nullptr, false);
    if (!json.is_object() || !json.value("pitch", Json{}).is_array() || !json.value("phonemes", Json{}).is_array()) {
        return std::nullopt;
    }
    RenderDetails details;
    for (const Json& notice : json.value("notices", Json::array())) {
        if (notice.is_string()) {
            details.notices.push_back(notice.get<std::string>());
        }
    }
    for (const Json& value : json.at("pitch")) {
        details.pitch.push_back(value.is_number() ? value.get<double>() : std::numeric_limits<double>::quiet_NaN());
    }
    for (const Json& timing : json.at("phonemes")) {
        if (timing.is_object() && timing.value("phoneme", Json{}).is_string() &&
            timing.value("start", Json{}).is_number() && timing.value("length", Json{}).is_number()) {
            details.phonemes.push_back({.phoneme = timing.at("phoneme").get<std::string>(),
                                        .start = timing.at("start").get<double>(),
                                        .length = timing.at("length").get<double>()});
        }
    }
    return details;
}

}  // namespace emerick::vocal
