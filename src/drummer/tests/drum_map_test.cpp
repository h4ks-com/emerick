#include "emerick/drummer/drum_map.hpp"

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <vector>

#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/performer.hpp"

using namespace emerick::drummer;

TEST_CASE("the General MIDI map plays each piece on its General MIDI drum note") {
    const DrumMap map = generalMidiMap();
    CHECK(map.channel == 10);
    CHECK(noteFor(map, KitPiece::Kick) == 36);
    CHECK(noteFor(map, KitPiece::SideStick) == 37);
    CHECK(noteFor(map, KitPiece::HiHatPedal) == 44);
    CHECK(noteFor(map, KitPiece::Ride) == 51);
    CHECK(noteFor(map, KitPiece::RideBell) == 53);
}

TEST_CASE("the General MIDI map plays ghost notes and rimshots on the snare") {
    const DrumMap map = generalMidiMap();
    CHECK(noteFor(map, KitPiece::SnareGhost) == 38);
    CHECK(noteFor(map, KitPiece::SnareRim) == 38);
}

TEST_CASE("a kit without a piece plays the piece it falls back to") {
    DrumMap map = generalMidiMap();
    map.notes.at(index(KitPiece::RideBell)) = std::nullopt;
    map.notes.at(index(KitPiece::HiHatPedal)) = std::nullopt;
    map.notes.at(index(KitPiece::TomFloor)) = std::nullopt;
    map.notes.at(index(KitPiece::TomMid)) = std::nullopt;
    CHECK(noteFor(map, KitPiece::RideBell) == 51);
    CHECK(noteFor(map, KitPiece::HiHatPedal) == 42);
    CHECK(noteFor(map, KitPiece::TomFloor) == 48);
}

TEST_CASE("notes go out on the map's channel and pieces the kit cannot play are left out") {
    DrumMap map;
    map.channel = 2;
    map.notes.at(index(KitPiece::Snare)) = 40;
    const std::vector<DrumEvent> events{{.at = 0, .piece = KitPiece::Kick, .velocity = 100},
                                        {.at = 960, .piece = KitPiece::SnareGhost, .velocity = 30}};
    const std::vector<DrumNote> notes = toNotes(events, map);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].at == 960);
    CHECK(notes[0].channel == 2);
    CHECK(notes[0].note == 40);
    CHECK(notes[0].velocity == 30);
    CHECK(notes[0].length > 0);
}
