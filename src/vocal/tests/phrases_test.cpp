#include "emerick/vocal/phrases.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <vector>

using namespace emerick::vocal;
using Catch::Approx;

namespace {

SungNote note(double start, double length, int pitch = 60) {
    return {.start = start, .length = length, .pitch = pitch, .lyric = "la", .phonemes = {}};
}

}  // namespace

TEST_CASE("notes split into phrases at rests of at least the phrase gap, each with a lead-in and a tail") {
    const std::vector<TimedPhrase> phrases =
        splitPhrases({note(3.5, 0.5), note(1.0, 0.5), note(1.6, 0.5), note(2.1, 0.5, 62)});
    REQUIRE(phrases.size() == 2);
    CHECK(phrases[0].start == Approx(1.0 - kLeadInSeconds));
    REQUIRE(phrases[0].phrase.notes.size() == 3);
    CHECK(phrases[0].phrase.notes[0].start == Approx(kLeadInSeconds));
    CHECK(phrases[0].phrase.notes[2].pitch == 62);
    CHECK(phrases[0].phrase.length == Approx(2.6 + kTailSeconds - phrases[0].start));
    CHECK(phrases[1].start == Approx(3.5 - kLeadInSeconds));
    CHECK(phrases[1].phrase.notes.size() == 1);
    CHECK(phrases[1].phrase.length == Approx(0.5 + kLeadInSeconds + kTailSeconds));
}

TEST_CASE("a phrase lead-in stops at the song start, a tail stops at the next phrase and overlaps are cut") {
    const std::vector<TimedPhrase> phrases = splitPhrases({note(0.05, 1.0), note(0.5, 0.2, 64), note(0.9, 0.2)});
    REQUIRE(phrases.size() == 1);
    CHECK(phrases[0].start == 0.0);
    REQUIRE(phrases[0].phrase.notes.size() == 3);
    CHECK(phrases[0].phrase.notes[0].length == Approx(0.45));

    const std::vector<TimedPhrase> close = splitPhrases({note(0.0, 1.0), note(1.35, 0.5)});
    REQUIRE(close.size() == 2);
    CHECK(close[0].start + close[0].phrase.length == Approx(close[1].start));
    CHECK(splitPhrases({}).empty());
}

TEST_CASE("a lyric in brackets spells its phonemes, and any other lyric spells none") {
    CHECK(spelledPhonemes("[hh ow l d]") == std::vector<std::string>{"hh", "ow", "l", "d"});
    CHECK(spelledPhonemes("[ en/aa  n ]") == std::vector<std::string>{"en/aa", "n"});
    CHECK(spelledPhonemes("[]").empty());
    CHECK(spelledPhonemes("hold").empty());
    CHECK(spelledPhonemes("[hold").empty());
}
