#include "emerick/vocal/utau_singer.hpp"

#include <sndfile.h>

#include <QStringDecoder>
#include <QTemporaryDir>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cmath>
#include <fstream>
#include <numbers>
#include <random>
#include <ranges>
#include <string>
#include <vector>

using namespace emerick::vocal;

namespace {

constexpr int kRate = 44100;
constexpr double kToneHz = 220.0;
constexpr double kNoiseSeconds = 0.06;
constexpr double kToneSeconds = 0.5;

// A harmonic tone, after a noise burst that stands in for a consonant when withConsonant is set.
void writeSample(const std::filesystem::path& file, bool withConsonant) {
    std::mt19937 random(7);
    std::uniform_real_distribution<double> noise(-0.3, 0.3);
    std::vector<double> samples;
    if (withConsonant) {
        samples = std::views::iota(0, static_cast<int>(kNoiseSeconds * kRate)) |
                  std::views::transform([&](int) { return noise(random); }) | std::ranges::to<std::vector>();
    }
    for (int index = 0; index < static_cast<int>(kToneSeconds * kRate); ++index) {
        double sum = 0.0;
        for (int harmonic = 1; harmonic <= 8; ++harmonic) {
            sum += std::sin(2.0 * std::numbers::pi * kToneHz * harmonic * index / kRate) / harmonic;
        }
        samples.push_back(0.3 * sum);
    }
    SF_INFO info{.frames = 0,
                 .samplerate = kRate,
                 .channels = 1,
                 .format = SF_FORMAT_WAV | SF_FORMAT_PCM_16,
                 .sections = 0,
                 .seekable = 0};
    SNDFILE* sound = sf_open(file.c_str(), SFM_WRITE, &info);
    REQUIRE(sound != nullptr);
    sf_writef_double(sound, samples.data(), static_cast<sf_count_t>(samples.size()));
    sf_close(sound);
}

void writeText(const std::filesystem::path& file, const std::string& text) {
    std::ofstream(file, std::ios::binary) << text;
}

// A bank with a root oto.ini in UTF-8 and a subbank oto.ini in Shift_JIS.
struct Bank {
    QTemporaryDir dir;
    std::filesystem::path folder{dir.path().toStdString()};

    Bank() {
        writeSample(folder / "a.wav", false);
        writeSample(folder / "ka.wav", true);
        writeSample(folder / "aka.wav", true);
        writeText(folder / "oto.ini",
                  "a.wav=a,0,40,0,20,10\r\n"
                  "a.wav=あ,0,40,0,20,10\r\n"
                  "ka.wav=か,0,100,0,60,10\r\n"
                  "ka.wav=- か,0,100,0,60,10\r\n"
                  "ka.wav=- か↑,0,100,0,20,10\r\n"
                  "aka.wav=a か,0,100,0,60,30\r\n");
        writeText(folder / "prefix.map", "C5\t\t↑\r\n");
        std::filesystem::create_directory(folder / "sub");
        writeSample(folder / "sub" / "sa.wav", true);
        // Shift_JIS for さ, which is not valid UTF-8.
        writeText(folder / "sub" / "oto.ini", "sa.wav=\x82\xb3,0,100,0,60,10\r\n");
    }
};

SungNote note(double start, double length, int pitch, const std::string& lyric) {
    return {.start = start, .length = length, .pitch = pitch, .lyric = lyric, .phonemes = {}};
}

Phrase phrase(std::vector<SungNote> notes, double length) {
    return {.notes = std::move(notes), .length = length, .pitchOffset = {}, .language = {}, .sampleRate = kRate};
}

SungPhrase sing(Singer& singer, const Phrase& sung) {
    const std::atomic<bool> stop{false};
    std::optional<SungPhrase> result = singer.sing(sung, stop);
    REQUIRE(result);
    return *std::move(result);
}

// The f0 of the samples around seconds, from the strongest autocorrelation between 80 and 1000 Hz.
double f0At(const SungPhrase& sung, double seconds) {
    constexpr int kWindow = 2048;
    const auto first = static_cast<std::size_t>(seconds * sung.sampleRate) - kWindow / 2;
    const auto correlation = [&](int lag) {
        double sum = 0.0;
        for (std::size_t index = 0; index < kWindow; ++index) {
            sum += sung.samples[first + index] * sung.samples[first + index + static_cast<std::size_t>(lag)];
        }
        return sum;
    };
    const int shortest = sung.sampleRate / 1000;
    const int longest = sung.sampleRate / 80;
    const int best = std::ranges::max(std::views::iota(shortest, longest), {}, correlation);
    const double before = correlation(best - 1);
    const double at = correlation(best);
    const double after = correlation(best + 1);
    const double shift = 0.5 * (before - after) / (before - 2 * at + after);
    return sung.sampleRate / (best + shift);
}

double cents(double hertz, int midiNote) {
    return 1200.0 * std::log2(hertz / (440.0 * std::exp2((midiNote - 69) / 12.0)));
}

std::vector<std::string> phonemes(const SungPhrase& sung) {
    return sung.phonemes | std::views::transform(&PhonemeTiming::phoneme) | std::ranges::to<std::vector>();
}

}  // namespace

TEST_CASE("the utau singer sings each note at its pitch for the phrase's length") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    const SungPhrase sung = sing(*singer, phrase({note(0.1, 0.4, 53, "a"), note(0.5, 0.4, 64, "ka")}, 1.0));
    CHECK(sung.samples.size() == static_cast<std::size_t>(kRate));
    CHECK(std::abs(cents(f0At(sung, 0.3), 53)) < 30.0);
    CHECK(std::abs(cents(f0At(sung, 0.75), 64)) < 30.0);
    CHECK(sung.pitch.size() == 200);
    CHECK(sung.pitch[60] == 53.0);
    CHECK(std::isnan(sung.pitch[195]));
    CHECK(singer->version() == "utau-world-2");
}

TEST_CASE("a pitch offset of a hundred cents raises the sung pitch a semitone") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    Phrase raised = phrase({note(0.1, 0.5, 60, "a")}, 0.7);
    raised.pitchOffset = std::vector<double>(140, 100.0);
    CHECK(std::abs(cents(f0At(sing(*singer, raised), 0.35), 61)) < 30.0);
}

TEST_CASE("the utau singer resamples to the phrase's sample rate") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    Phrase phrase48 = phrase({note(0.1, 0.4, 62, "a")}, 0.6);
    phrase48.sampleRate = 48000;
    const SungPhrase sung = sing(*singer, phrase48);
    CHECK(sung.samples.size() == 28800);
    CHECK(std::abs(cents(f0At(sung, 0.3), 62)) < 30.0);
}

TEST_CASE(
    "romaji and kana lyrics pick the voice's aliases, and a vowel before a syllable picks its VCV alias, and "
    "prefix.map picks its pitch's samples") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.3, 60, "ka")}, 0.5))) == std::vector<std::string>{"- か"});
    CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.3, 60, "カ")}, 0.5))) == std::vector<std::string>{"- か"});
    CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.3, 60, "a"), note(0.4, 0.3, 60, "か")}, 0.8))) ==
          std::vector<std::string>{"あ", "a か"});
    CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.2, 60, "a"), note(0.5, 0.2, 60, "ka")}, 0.8))) ==
          std::vector<std::string>{"あ", "- か"});
    const SungPhrase high = sing(*singer, phrase({note(0.1, 0.3, 72, "ka")}, 0.5));
    CHECK(phonemes(high) == std::vector<std::string>{"- か"});
    CHECK(high.phonemes.at(0).start == Catch::Approx(0.08).margin(0.002));
    if (QStringDecoder("Shift_JIS").isValid()) {
        CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.3, 60, "sa")}, 0.5))) == std::vector<std::string>{"さ"});
    }
}

TEST_CASE("a held vowel lyric extends the note before it, and spelled phonemes are sung as they are") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    const SungPhrase held = sing(*singer, phrase({note(0.1, 0.3, 60, "ka"), note(0.4, 0.3, 62, "+~")}, 0.8));
    REQUIRE(held.phonemes.size() == 1);
    CHECK(std::abs(cents(f0At(held, 0.6), 62)) < 30.0);

    SungNote spelled = note(0.1, 0.3, 60, "anything");
    spelled.phonemes = {"a"};
    CHECK(phonemes(sing(*singer, phrase({spelled}, 0.5))) == std::vector<std::string>{"a"});
}

TEST_CASE("a word followed by a + note per further syllable sings one syllable per note") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.3, 60, "aka"), note(0.4, 0.3, 60, "+")}, 0.8))) ==
          std::vector<std::string>{"あ", "a か"});
    CHECK(phonemes(sing(*singer, phrase({note(0.1, 0.3, 60, "あか"), note(0.4, 0.3, 60, "+")}, 0.8))) ==
          std::vector<std::string>{"あ", "a か"});
}

TEST_CASE("an unknown lyric throws a sing error that names it") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    const std::atomic<bool> stop{false};
    CHECK_THROWS_MATCHES(singer->sing(phrase({note(0.1, 0.3, 60, "a"), note(0.5, 0.3, 60, "zzz")}, 1.0), stop),
                         SingError,
                         Catch::Matchers::MessageMatches(Catch::Matchers::ContainsSubstring("\"zzz\"") &&
                                                         Catch::Matchers::ContainsSubstring("note 2")));
}

TEST_CASE("a set stop makes the utau singer return nothing") {
    Bank bank;
    const std::unique_ptr<Singer> singer = openUtauSinger(bank.folder);
    const std::atomic<bool> stop{true};
    CHECK_FALSE(singer->sing(phrase({note(0.1, 0.3, 60, "a")}, 0.5), stop));
}

TEST_CASE("a folder without an oto.ini opens no utau singer") {
    const QTemporaryDir dir;
    writeSample(std::filesystem::path(dir.path().toStdString()) / "a.wav", false);
    CHECK_THROWS_AS(openUtauSinger(dir.path().toStdString()), SingError);
}
