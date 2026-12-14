#include <catch2/catch_test_macros.hpp>
#include <string>
#include <variant>

#include "emerick/app/note_edit.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

struct CleanupRig {
    ProjectRig rig;
    std::string track = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    std::string clip = rig.run("midi.addClip", {{"track", track}, {"at", 0}, {"length", 15360}}).at("id");

    void add(int pitch, core::Ticks start, core::Ticks length, int velocity = 100) const {
        rig.run("midi.addNote",
                {{"clip", clip}, {"pitch", pitch}, {"start", start}, {"length", length}, {"velocity", velocity}});
    }

    [[nodiscard]] const model::MidiClip& midi() const {
        return std::get<model::MidiClip>(*rig.controller->project().findClip(model::ClipId{clip})->clip);
    }
};

}  // namespace

TEST_CASE("baking the pedal changes lengths and removes CC 64 as one undo step") {
    CleanupRig keys;
    keys.add(60, 0, 480);
    keys.rig.run("midi.setControl", {{"clip", keys.clip},
                                     {"lane", "cc64"},
                                     {"from", 0},
                                     {"to", 3000},
                                     {"points", {{{"at", 0}, {"value", 127}}, {{"at", 2000}, {"value", 0}}}}});
    REQUIRE(keys.rig.run("project.clipEvents", {{"clip", keys.clip}}).at("controls").contains("cc64"));

    const Json result = keys.rig.run("midi.bakeSustain", {{"clip", keys.clip}, {"mode", "pedal"}});

    CHECK(result.at("notesChanged") == 1);
    CHECK(keys.midi().notes.at(0).length == 2000);
    CHECK(keys.midi().events.empty());
    CHECK(keys.rig.controller->project().undoName() == "bake sustain");
    keys.rig.run("project.undo");
    CHECK(keys.midi().notes.at(0).length == 480);
    CHECK(keys.midi().events.size() == 2);
}

TEST_CASE("baking legato rings chords into the next chord and rejects an unknown mode") {
    CleanupRig keys;
    for (const int pitch : {60, 64, 67}) {
        keys.add(pitch, 0, 200);
        keys.add(pitch + 2, 1920, 200);
    }

    keys.rig.run("midi.bakeSustain", {{"clip", keys.clip}, {"mode", "legato"}, {"overlapTicks", 10}});

    CHECK(keys.midi().notes.at(0).length == 1930);
    CHECK_THROWS_AS(keys.rig.run("midi.bakeSustain", {{"clip", keys.clip}, {"mode", "sloppy"}}), AppError);
}

TEST_CASE("midi findMishits lists flagged notes with their ids and positions and changes nothing") {
    CleanupRig keys;
    for (const int pitch : {60, 64, 67}) {
        keys.add(pitch, 0, 960);
    }
    keys.add(72, 0, 960, 40);
    keys.add(62, 3840, 30);

    const Json result = keys.rig.run("midi.findMishits", {{"clip", keys.clip}});

    const Json& mishits = result.at("clips").at(0).at("mishits");
    REQUIRE(mishits.size() == 2);
    CHECK(mishits.at(0).at("reasons") == Json::array({"tooSoft"}));
    CHECK(mishits.at(1).at("reasons") == Json::array({"tooShort"}));
    CHECK(mishits.at(1).at("position") == "2.1.0");
    CHECK(keys.midi().notes.size() == 5);

    const Json byTrack = keys.rig.run("midi.findMishits", {{"track", keys.track}});
    CHECK(byTrack.at("clips").at(0).at("mishits").size() == 2);
}
