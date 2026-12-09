// Renders a phrase with a UTAU or DiffSinger voice into a mono float WAV and prints what it sang as JSON.
// Usage: emerick_vocal_render <phrase.json> <voice folder> <out.wav> [vocoder folder]
// The phrase JSON holds notes [{start, length, pitch, lyric, phonemes}] in seconds, and optionally length,
// language, speaker, expression {gender, velocity, breathiness, energy, tension, voicing}, sampleRate and
// pitchOffset.

#include <sndfile.h>

#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "emerick/engine/sound_file.hpp"
#include "emerick/vocal/diffsinger_singer.hpp"
#include "emerick/vocal/utau_singer.hpp"

namespace {

using Json = nlohmann::json;

emerick::vocal::Phrase phraseOf(const Json& json) {
    emerick::vocal::Phrase phrase;
    for (const Json& note : json.at("notes")) {
        phrase.notes.push_back({.start = note.at("start").get<double>(),
                                .length = note.at("length").get<double>(),
                                .pitch = note.at("pitch").get<int>(),
                                .lyric = note.value("lyric", std::string{}),
                                .phonemes = note.value("phonemes", std::vector<std::string>{})});
    }
    const double end = phrase.notes.empty() ? 0.0 : phrase.notes.back().start + phrase.notes.back().length;
    phrase.length = json.value("length", end + 0.5);
    phrase.language = json.value("language", std::string{});
    phrase.speaker = json.value("speaker", std::string{});
    phrase.expression = emerick::vocal::expressionFromJson(json.value("expression", Json::object()));
    phrase.sampleRate = json.value("sampleRate", 44100);
    phrase.pitchOffset = json.value("pitchOffset", std::vector<double>{});
    return phrase;
}

std::unique_ptr<emerick::vocal::Singer> singerOf(const std::filesystem::path& voice,
                                                 const std::filesystem::path& vocoders) {
    if (std::filesystem::exists(voice / "dsconfig.yaml")) {
        return emerick::vocal::openDiffSinger(voice, vocoders);
    }
    return emerick::vocal::openUtauSinger(voice);
}

bool writeWav(const std::string& file, std::span<const float> samples, int sampleRate) {
    SF_INFO info{.frames = 0,
                 .samplerate = sampleRate,
                 .channels = 1,
                 .format = SF_FORMAT_WAV | SF_FORMAT_FLOAT,
                 .sections = 0,
                 .seekable = 0};
    const emerick::engine::SndFile wav(emerick::engine::openSoundFile(file, SFM_WRITE, &info));
    return wav && std::cmp_equal(sf_writef_float(wav.get(), samples.data(), static_cast<sf_count_t>(samples.size())),
                                 samples.size());
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): running out of memory while rendering ends the tool.
int main(int argc, char** argv) {
    const std::span arguments(argv, static_cast<std::size_t>(argc));
    if (arguments.size() != 4 && arguments.size() != 5) {
        std::cerr << "usage: emerick_vocal_render <phrase.json> <voice folder> <out.wav> [vocoder folder]\n";
        return 2;
    }
    try {
        const emerick::vocal::Phrase phrase = phraseOf(Json::parse(std::ifstream(arguments[1])));
        const auto singer = singerOf(arguments[2], arguments.size() == 5 ? arguments[4] : "");
        const std::atomic<bool> stop = false;
        const std::optional<emerick::vocal::SungPhrase> sung = singer->sing(phrase, stop);
        if (!sung || !writeWav(arguments[3], sung->samples, sung->sampleRate)) {
            std::cerr << "cannot write " << arguments[3] << '\n';
            return 1;
        }
        Json phonemes = Json::array();
        for (const auto& phoneme : sung->phonemes) {
            phonemes.push_back({{"phoneme", phoneme.phoneme}, {"start", phoneme.start}, {"length", phoneme.length}});
        }
        Json pitch = Json::array();
        for (const double note : sung->pitch) {
            pitch.push_back(std::isnan(note) ? Json(nullptr) : Json(note));
        }
        std::cout << Json{{"phonemes", phonemes}, {"pitch", pitch}}.dump() << '\n';
    } catch (const emerick::vocal::SingError& failed) {
        std::cerr << failed.what() << '\n';
        return 1;
    } catch (const Json::exception& failed) {
        std::cerr << arguments[1] << ": " << failed.what() << '\n';
        return 1;
    }
    return 0;
}
