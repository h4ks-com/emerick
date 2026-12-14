#include "emerick/model/sustain.hpp"

#include <catch2/catch_test_macros.hpp>
#include <vector>

using namespace emerick;
using namespace emerick::model;

namespace {

MidiEvent pedal(Ticks at, int value, int channel = 0) {
    return {at, {static_cast<std::uint8_t>(0xB0 + channel), 64, static_cast<std::uint8_t>(value)}};
}

const Note& at(const MidiClip& clip, int pitch, Ticks start) {
    return *std::ranges::find_if(clip.notes,
                                 [&](const Note& note) { return note.pitch == pitch && note.start == start; });
}

}  // namespace

TEST_CASE("pedal mode lets a note released under the pedal ring until the pedal comes up") {
    MidiClip clip{.length = 4000};
    clip.notes = {{.pitch = 60, .start = 0, .length = 500}, {.pitch = 64, .start = 1500, .length = 300}};
    clip.events = {pedal(100, 127), pedal(1000, 0), pedal(1200, 0), {50, {0xB0, 7, 90}}};

    const SustainResult result = bakeSustain(clip, {.mode = SustainMode::pedal});

    CHECK(at(clip, 60, 0).length == 1000);
    CHECK(at(clip, 64, 1500).length == 300);
    CHECK(result.notesChanged == 1);
    CHECK(result.pedalEventsRemoved == 3);
    CHECK(clip.events == std::vector<MidiEvent>{{50, {0xB0, 7, 90}}});
}

TEST_CASE("a pedal still down at the clip end holds notes to the end, and each channel has its own pedal") {
    MidiClip clip{.length = 3000};
    clip.notes = {{.pitch = 60, .start = 100, .length = 200}, {.pitch = 62, .start = 100, .length = 200, .channel = 2}};
    clip.events = {pedal(0, 127)};

    bakeSustain(clip, {.mode = SustainMode::pedal});

    CHECK(at(clip, 60, 100).length == 2900);
    CHECK(at(clip, 62, 100).length == 200);
}

TEST_CASE("a repeated pitch ends the note before it by the retrigger gap") {
    MidiClip clip{.length = 4000};
    clip.notes = {{.pitch = 60, .start = 0, .length = 100}, {.pitch = 60, .start = 1000, .length = 100}};
    clip.events = {pedal(0, 127), pedal(3000, 0)};

    bakeSustain(clip, {.mode = SustainMode::pedal, .retriggerGap = 20});

    CHECK(at(clip, 60, 0).length == 980);
    CHECK(at(clip, 60, 1000).length == 2000);
}

TEST_CASE("legato mode rings each chord into the next and each bass note into the next bass note") {
    MidiClip clip{.length = 8000};
    clip.notes = {{.pitch = 36, .start = 0, .length = 200},    {.pitch = 60, .start = 0, .length = 200},
                  {.pitch = 64, .start = 10, .length = 200},   {.pitch = 67, .start = 0, .length = 200},
                  {.pitch = 43, .start = 1500, .length = 200}, {.pitch = 62, .start = 2000, .length = 200},
                  {.pitch = 65, .start = 2000, .length = 200}, {.pitch = 69, .start = 2000, .length = 200},
                  {.pitch = 38, .start = 3000, .length = 200}};

    bakeSustain(clip, {.mode = SustainMode::legato, .overlap = 30});

    CHECK(at(clip, 60, 0).length == 2030);
    CHECK(at(clip, 64, 10).length == 2020);
    CHECK(at(clip, 67, 0).length == 2030);
    CHECK(at(clip, 36, 0).length == 1530);
    CHECK(at(clip, 43, 1500).length == 1530);
    CHECK(at(clip, 62, 2000).length == 200);
    CHECK(at(clip, 38, 3000).length == 200);
}

TEST_CASE("legato mode keeps repeated chord pitches apart") {
    MidiClip clip{.length = 2010};
    clip.notes = {{.pitch = 60, .start = 0, .length = 100},
                  {.pitch = 64, .start = 0, .length = 100},
                  {.pitch = 60, .start = 1000, .length = 100},
                  {.pitch = 64, .start = 1000, .length = 100},
                  {.pitch = 67, .start = 1000, .length = 100}};

    bakeSustain(clip, {.mode = SustainMode::legato, .overlap = 50, .retriggerGap = 20});

    CHECK(at(clip, 60, 0).length == 980);
    CHECK(at(clip, 64, 0).length == 980);
    CHECK(at(clip, 60, 1000).length == 100);
}

TEST_CASE("legato mode leaves the drum channel alone") {
    MidiClip clip{.length = 4000};
    clip.notes = {{.pitch = 36, .start = 0, .length = 100, .channel = 10},
                  {.pitch = 38, .start = 1000, .length = 100, .channel = 10}};

    const SustainResult result = bakeSustain(clip, {.mode = SustainMode::legato});

    CHECK(result.notesChanged == 0);
}
