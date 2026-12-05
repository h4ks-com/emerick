#include "render_cache.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <limits>
#include <ranges>
#include <system_error>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/registry.hpp"

namespace emerick::vocal {

namespace {

using app::Json;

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
            {"sampleRate", phrase.sampleRate}};
}

std::vector<float> resampled(const std::vector<float>& samples, int from, int to) {
    if (from == to || samples.empty()) {
        return samples;
    }
    const double ratio = static_cast<double>(from) / static_cast<double>(to);
    const auto frames = static_cast<std::size_t>(std::round(static_cast<double>(samples.size()) / ratio));
    return std::views::iota(std::size_t{0}, frames) | std::views::transform([&](std::size_t frame) {
               const double at = static_cast<double>(frame) * ratio;
               const auto index = std::min(static_cast<std::size_t>(at), samples.size() - 1);
               const std::size_t next = std::min(index + 1, samples.size() - 1);
               const auto progress = static_cast<float>(at - static_cast<double>(index));
               return samples[index] + (samples[next] - samples[index]) * progress;
           }) |
           std::ranges::to<std::vector>();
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
    const std::filesystem::path sidecar = sidecarFile(folder, key);
    const std::filesystem::path partialSidecar = folder / (key + ".part.json");
    {
        std::ofstream file(partialSidecar);
        file << Json{{"pitch", sung.pitch}, {"phonemes", phonemes}}.dump();
        if (!file) {
            throw app::AppError("cannot write the vocal render sidecar " + partialSidecar.string());
        }
    }
    replace(partialSidecar, sidecar);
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
