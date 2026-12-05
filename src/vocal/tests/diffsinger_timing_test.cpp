#include "emerick/vocal/diffsinger_timing.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace emerick::vocal;
using Catch::Approx;

namespace {

constexpr double kFrame = 0.01;

void checkPhone(const Phone& phone, const std::string& phoneme, double start, double end) {
    CHECK(phone.phoneme == phoneme);
    CHECK(phone.start == Approx(start));
    CHECK(phone.end == Approx(end));
}

}  // namespace

TEST_CASE("durations round to frames on their running sum") {
    CHECK(framesOf(std::vector{0.014, 0.014, 0.014}, kFrame) == std::vector<std::int64_t>{2, 1, 2});
    CHECK_THROWS_AS(framesOf(std::vector{-0.1}, kFrame), SingError);
}

TEST_CASE("leading consonants keep their predicted length and each group stretches over its note") {
    const Sentence sentence{{.start = -0.5, .pitch = 60, .phonemes = {"SP", "k"}},
                            {.start = 0.0, .pitch = 60, .phonemes = {"a", "n"}},
                            {.start = 1.0, .pitch = 62, .phonemes = {"o"}},
                            {.start = 2.0, .pitch = 62, .phonemes = {}}};
    const std::vector<Phone> phones = alignSentence(sentence, std::vector{10.0, 5.0, 30.0, 10.0, 50.0}, kFrame);
    REQUIRE(phones.size() == 4);
    checkPhone(phones[0], "k", -0.05, 0.0);
    checkPhone(phones[1], "a", 0.0, 0.75);
    checkPhone(phones[2], "n", 0.75, 1.0);
    checkPhone(phones[3], "o", 1.0, 2.0);
}

TEST_CASE("sentences join with each phone cut at the start of the next") {
    const std::vector<Phone> phones =
        joinSentences({{{.phoneme = "a", .start = 0.0, .end = 1.0}},
                       {{.phoneme = "k", .start = 0.9, .end = 1.0}, {.phoneme = "o", .start = 1.0, .end = 2.0}}});
    checkPhone(phones[0], "a", 0.0, 0.9);
    checkPhone(phones[1], "k", 0.9, 1.0);
}

TEST_CASE("the padded timeline has SP before, after and in every gap") {
    const std::vector<Segment> segments = paddedSegments(
        {{.phoneme = "a", .start = 0.0, .end = 1.0}, {.phoneme = "o", .start = 1.5, .end = 2.0}}, kFrame);
    REQUIRE(segments.size() == 5);
    CHECK(segments[0].phoneme == "SP");
    CHECK(segments[0].length == Approx(kPaddingFrames * kFrame));
    CHECK(segments[1].phone == 0);
    CHECK(segments[2].phoneme == "SP");
    CHECK(segments[2].length == Approx(0.5));
    CHECK(segments[3].phone == 1);
    CHECK(segments[4].phoneme == "SP");
}

TEST_CASE("the note timeline marks rests, holds a slur's rest and sings rests at the nearest note") {
    const PhonemeDictionary dictionary{.symbols = {{"a", PhonemeKind::Vowel}, {"k", PhonemeKind::Consonant}},
                                       .words = {}};
    const std::vector<SungNote> notes{{.start = 0.0, .length = 1.0, .pitch = 60, .lyric = "ka", .phonemes = {}},
                                      {.start = 1.0, .length = 0.5, .pitch = 62, .lyric = "+", .phonemes = {}},
                                      {.start = 2.0, .length = 1.0, .pitch = 64, .lyric = "k", .phonemes = {}}};
    const std::vector<Phone> phones{{.phoneme = "k", .start = -0.05, .end = 0.0},
                                    {.phoneme = "a", .start = 0.0, .end = 1.5},
                                    {.phoneme = "k", .start = 2.0, .end = 3.0}};
    const NoteTimeline timeline = noteTimeline(notes, phones, -0.125, kFrame, 400, dictionary);
    CHECK(timeline.rest == std::vector<std::uint8_t>{1, 0, 0, 1, 1, 1});
    CHECK(timeline.pitch == std::vector<float>{60, 60, 62, 62, 62, 62});
    CHECK(timeline.frames.front() == 13);
    std::int64_t total = 0;
    for (const std::int64_t frames : timeline.frames) {
        total += frames;
    }
    CHECK(total == 400);
}

TEST_CASE("frames fit a total by changing the last ones") {
    CHECK(fitFrames({3, 4, 5}, 14) == std::vector<std::int64_t>{3, 4, 7});
    CHECK(fitFrames({3, 4, 2}, 5) == std::vector<std::int64_t>{3, 2, 0});
    CHECK_THROWS_AS(fitFrames({1}, -1), SingError);
}

TEST_CASE("a held line fills its gaps and a line reads between its steps") {
    const double gap = std::nan("");
    CHECK(heldLine({gap, 60, gap, 62, gap}, 0) == std::vector<double>{60, 60, 60, 62, 62});
    CHECK(heldLine({gap}, 7) == std::vector<double>{7});
    const std::vector<double> line{60, 62, gap};
    CHECK(lineAt(line, kFrame, 0.005) == Approx(61));
    CHECK(lineAt(line, kFrame, -1.0) == Approx(60));
    CHECK(lineAt(line, kFrame, 0.014) == Approx(62));
}
