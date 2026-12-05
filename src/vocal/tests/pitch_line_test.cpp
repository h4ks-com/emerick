#include "emerick/vocal/pitch_line.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>

using namespace emerick::vocal;

TEST_CASE("the note pitch line holds each note, glides between touching notes and leaves rests empty") {
    Phrase phrase{.notes = {{.start = 0.0, .length = 0.5, .pitch = 60, .lyric = "la", .phonemes = {}},
                            {.start = 0.5, .length = 0.5, .pitch = 64, .lyric = "la", .phonemes = {}},
                            {.start = 1.5, .length = 0.5, .pitch = 67, .lyric = "la", .phonemes = {}}},
                  .length = 2.0,
                  .pitchOffset = {},
                  .language = {},
                  .sampleRate = 44100};
    const std::vector<double> line = notePitchLine(phrase);
    REQUIRE(line.size() == 400);
    CHECK(line[50] == 60.0);
    CHECK(line[101] > 60.0);
    CHECK(line[101] < 64.0);
    CHECK(line[150] == 64.0);
    CHECK(std::isnan(line[250]));
    CHECK(line[350] == 67.0);

    phrase.pitchOffset = std::vector<double>(100, 50.0);
    CHECK(withPitchOffset(line, phrase)[50] == Catch::Approx(60.5));
    CHECK(withPitchOffset(line, phrase)[150] == 64.0);
}
