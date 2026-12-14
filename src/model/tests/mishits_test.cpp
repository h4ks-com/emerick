#include "emerick/model/mishits.hpp"

#include <catch2/catch_test_macros.hpp>
#include <vector>

using namespace emerick;
using namespace emerick::model;

namespace {

constexpr Ticks kBar = 3840;

std::vector<MishitReason> reasonsOf(const std::vector<Mishit>& found, const Note& note) {
    const auto hit = std::ranges::find(found, note.id, &Mishit::note);
    return hit == found.end() ? std::vector<MishitReason>{} : hit->reasons;
}

Note chordNote(int pitch, Ticks start, int velocity = 100) {
    return {.pitch = pitch, .velocity = velocity, .start = start, .length = 960};
}

}  // namespace

TEST_CASE("a note much softer than its chord is flagged and the chord is not") {
    MidiClip clip{.length = kBar};
    clip.notes = {chordNote(60, 0), chordNote(64, 0), chordNote(67, 0), chordNote(72, 0, 60)};

    const auto found = findMishits(clip, {});

    CHECK(found.size() == 1);
    CHECK(reasonsOf(found, clip.notes[3]) == std::vector{MishitReason::tooSoft});
}

TEST_CASE("a very short note is flagged and scales with the tick resolution") {
    MidiClip clip{.length = kBar};
    clip.notes = {{.pitch = 60, .start = 0, .length = 59}, {.pitch = 62, .start = 960, .length = 60}};

    const auto found = findMishits(clip, {});

    CHECK(reasonsOf(found, clip.notes[0]) == std::vector{MishitReason::tooShort});
    CHECK(found.size() == 1);
}

TEST_CASE("a pitch struck twice at once is double struck and the later strike is flagged") {
    MidiClip clip{.length = kBar};
    clip.notes = {chordNote(60, 0), chordNote(60, 50), chordNote(60, 960)};

    const auto found = findMishits(clip, {});

    CHECK(found.size() == 1);
    CHECK(reasonsOf(found, clip.notes[1]) == std::vector{MishitReason::doubleStruck});
}

TEST_CASE("the softer of two keys a semitone apart in one chord is flagged as the neighbour") {
    MidiClip clip{.length = kBar};
    clip.notes = {chordNote(60, 0, 100), chordNote(64, 0, 100), chordNote(65, 0, 90)};

    const auto found = findMishits(clip, {});

    CHECK(found.size() == 1);
    CHECK(reasonsOf(found, clip.notes[2]) == std::vector{MishitReason::neighbourKey});
}

TEST_CASE("a note the other repeats of a section play differently is flagged") {
    MidiClip clip{.length = 4 * kBar};
    for (Ticks repeat = 0; repeat < 4; ++repeat) {
        clip.notes.push_back(chordNote(repeat == 2 ? 63 : 64, repeat * kBar));
    }

    const auto found = findMishits(clip, {.sectionLength = kBar});

    CHECK(found.size() == 1);
    CHECK(reasonsOf(found, clip.notes[2]) == std::vector{MishitReason::differsFromRepeats});
    CHECK(findMishits(clip, {}).empty());
}

TEST_CASE("a chromatic neighbour that every repeat plays is not a mistake") {
    MidiClip clip{.length = 2 * kBar};
    for (Ticks repeat = 0; repeat < 2; ++repeat) {
        const Ticks at = repeat * kBar;
        clip.notes.push_back(chordNote(60, at, 100));
        clip.notes.push_back(chordNote(64, at, 100));
        clip.notes.push_back(chordNote(65, at, 90));
    }

    CHECK(findMishits(clip, {}).size() == 2);
    CHECK(findMishits(clip, {.sectionLength = kBar}).empty());
}

TEST_CASE("a downbeat played early is compared with the repeat it starts") {
    MidiClip clip{.length = 4 * kBar};
    for (Ticks repeat = 0; repeat < 4; ++repeat) {
        clip.notes.push_back(chordNote(repeat == 2 ? 63 : 64, (repeat * kBar) - (repeat == 2 ? 40 : 0)));
    }

    const auto found = findMishits(clip, {.sectionLength = kBar});

    CHECK(found.size() == 1);
    CHECK(reasonsOf(found, clip.notes[2]) == std::vector{MishitReason::differsFromRepeats});
}
