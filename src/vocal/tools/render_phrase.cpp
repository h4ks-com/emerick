#include <sndfile.h>

#include <atomic>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <vector>

#include "emerick/engine/sound_file.hpp"
#include "emerick/vocal/utau_singer.hpp"

using emerick::vocal::Phrase;
using emerick::vocal::SungNote;

namespace {

// {"length": 2.0, "pitchOffset": [cents, ...], "notes": [{"start": 0.0, "length": 0.5, "pitch": 60, "lyric": "ka"}]}
Phrase readPhrase(const std::string& file) {
    const nlohmann::json json = nlohmann::json::parse(std::ifstream(file));
    Phrase phrase{.notes = {},
                  .length = json.at("length").get<double>(),
                  .pitchOffset = json.value("pitchOffset", std::vector<double>{}),
                  .language = {},
                  .sampleRate = json.value("sampleRate", 44100)};
    for (const nlohmann::json& note : json.at("notes")) {
        phrase.notes.push_back(SungNote{.start = note.at("start").get<double>(),
                                        .length = note.at("length").get<double>(),
                                        .pitch = note.at("pitch").get<int>(),
                                        .lyric = note.at("lyric").get<std::string>(),
                                        .phonemes = note.value("phonemes", std::vector<std::string>{})});
    }
    return phrase;
}

int render(std::span<char*> args) {
    const Phrase phrase = readPhrase(args[1]);
    const std::atomic<bool> stop{false};
    const std::optional<emerick::vocal::SungPhrase> sung = emerick::vocal::openUtauSinger(args[2])->sing(phrase, stop);
    if (!sung) {
        return 1;
    }
    SF_INFO info{.frames = 0,
                 .samplerate = sung->sampleRate,
                 .channels = 1,
                 .format = SF_FORMAT_WAV | SF_FORMAT_PCM_16,
                 .sections = 0,
                 .seekable = 0};
    const emerick::engine::SndFile out(emerick::engine::openSoundFile(args[3], SFM_WRITE, &info));
    if (!out) {
        std::cerr << "cannot write " << args[3] << '\n';
        return 1;
    }
    sf_writef_float(out.get(), sung->samples.data(), static_cast<sf_count_t>(sung->samples.size()));
    for (const emerick::vocal::PhonemeTiming& phoneme : sung->phonemes) {
        std::cout << phoneme.start << '\t' << phoneme.length << '\t' << phoneme.phoneme << '\n';
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<char*> args(argv, static_cast<std::size_t>(argc));
    if (args.size() != 4) {
        std::fputs("usage: emerick_vocal_render <phrase.json> <voice folder> <out.wav>\n", stderr);
        return 2;
    }
    try {
        return render(args);
    } catch (const std::exception& error) {
        std::fputs(error.what(), stderr);
        std::fputs("\n", stderr);
        return 1;
    }
}
