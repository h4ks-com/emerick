#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <numbers>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/audio_file.hpp"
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

std::vector<float> chordProgression(const std::vector<std::vector<int>>& chords) {
    constexpr double kSecondsPerChord = 1.5;
    std::vector<float> samples;
    for (const auto& chord : chords) {
        for (int frame = 0; frame < static_cast<int>(kSecondsPerChord * kRate); ++frame) {
            double sample = 0;
            for (const int note : chord) {
                const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
                sample += std::sin(2 * std::numbers::pi * hz * frame / kRate) / static_cast<double>(chord.size());
            }
            samples.push_back(static_cast<float>(sample));
        }
    }
    return samples;
}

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

TEST_CASE("baking sustain from the menu shows how many notes changed, and a result without a message shows nothing") {
    CleanupRig keys;
    keys.add(60, 0, 200);
    keys.add(64, 960, 200);
    QStringList notices;
    QObject::connect(&keys.rig.registry, &Registry::noticeRaised,
                     [&](const QString& title, const QString& text) { notices.append(title + ": " + text); });

    keys.rig.registry.activate("midi.bakeSustain", {{"clip", QString::fromStdString(keys.clip)}, {"mode", "legato"}});
    CHECK(notices == QStringList{"Bake sustain into note lengths: Changed 1 note"});
    keys.add(67, 1920, 200);
    keys.add(69, 2880, 200);
    keys.rig.registry.activate("midi.bakeSustain", {{"clip", QString::fromStdString(keys.clip)}, {"mode", "legato"}});
    CHECK(notices.back() == "Bake sustain into note lengths: Changed 2 notes");

    keys.rig.registry.activate("gameParam.add", {{"name", "danger"}});
    CHECK(notices.size() == 2);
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

TEST_CASE("clip MIDI actions read the selected MIDI clips before the clip open in the piano roll") {
    CleanupRig keys;
    keys.add(60, 0, 200);
    keys.add(64, 960, 200);
    const std::string other =
        keys.rig.run("midi.addClip", {{"track", keys.track}, {"at", 15360}, {"length", 3840}}).at("id");
    for (const core::Ticks start : {0, 960}) {
        keys.rig.run("midi.addNote", {{"clip", other}, {"pitch", 67}, {"start", start}, {"length", 200}});
    }
    const auto firstLength = [&](const std::string& clip) {
        return keys.rig.run("project.clipEvents", {{"clip", clip}}).at("notes").at(0).at("length").get<core::Ticks>();
    };
    keys.rig.run("midi.editClip", {{"clip", keys.clip}});
    keys.rig.run("view.togglePianoRoll");
    keys.rig.run("selection.clear");

    CHECK_FALSE(keys.rig.registry.appliesTo("midi.bakeSustain", {}));
    CHECK_THROWS_AS(keys.rig.run("midi.bakeSustain", {{"mode", "legato"}}), AppError);
    CHECK(firstLength(keys.clip) == 200);

    keys.rig.run("selection.set", {{"clips", {other}}});
    CHECK(keys.rig.registry.appliesTo("midi.bakeSustain", {}));
    keys.rig.run("midi.bakeSustain", {{"mode", "legato"}});
    CHECK(firstLength(other) > 200);
    CHECK(firstLength(keys.clip) == 200);
    CHECK(keys.rig.run("midi.findMishits").at("clips").at(0).at("clip") == other);
    CHECK(keys.rig.run("midi.detectKey") == keys.rig.run("midi.detectKey", {{"clip", other}}));

    keys.rig.run("selection.set", {{"clips", {keys.clip, other}}});
    CHECK(keys.rig.run("midi.findMishits").at("clips").size() == 2);

    keys.rig.run("selection.clear");
    keys.rig.run("midi.editClip", {{"clip", keys.clip}});
    keys.rig.run("midi.bakeSustain", {{"mode", "legato"}});
    CHECK(firstLength(keys.clip) > 200);

    const QVariantList menu = keys.rig.registry.menus().value(kClipContextMenu).toList();
    const auto inMenu = [&](const char* id) {
        return std::ranges::any_of(menu, [&](const QVariant& entry) { return entry.toMap().value("id") == id; });
    };
    CHECK(inMenu("midi.bakeSustain"));
    CHECK(inMenu("midi.findMishits"));
}

TEST_CASE("midi detectKey reads the key of a clip and a track") {
    CleanupRig keys;
    for (const auto& [pitch, start] : std::vector<std::pair<int, core::Ticks>>{
             {62, 0}, {66, 960}, {69, 1920}, {74, 2880}, {64, 3840}, {61, 4800}, {62, 5760}, {57, 6720}}) {
        keys.add(pitch, start, 960);
    }

    const Json byClip = keys.rig.run("midi.detectKey", {{"clip", keys.clip}});
    const Json byTrack = keys.rig.run("midi.detectKey", {{"track", keys.track}});

    CHECK(byClip.at("keys").at(0).at("key") == "D major");
    CHECK(byClip.at("keys").size() == 3);
    CHECK(byTrack.at("keys") == byClip.at("keys"));
}

TEST_CASE("midi detectKey refuses a clip with no pitched notes") {
    CleanupRig keys;
    keys.rig.run("midi.addNote", {{"clip", keys.clip}, {"pitch", 36}, {"start", 0}, {"channel", 10}});

    CHECK_THROWS_AS(keys.rig.run("midi.detectKey", {{"clip", keys.clip}}), AppError);
}

TEST_CASE("audio detectKey reads a file, a clip and a track") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Pad"}}).at("id");
    writeWav(rig.path("pad.wav"), {chordProgression({{57, 60, 64}, {62, 65, 69}, {52, 56, 59}, {57, 60, 64}})}, kRate);
    const std::string clip =
        rig.run("clip.import", {{"track", track}, {"path", rig.path("pad.wav").string()}, {"at", "1.1.0"}}).at("id");

    const Json byFile = rig.run("audio.detectKey", {{"path", rig.path("pad.wav").string()}});
    const Json byClip = rig.run("audio.detectKey", {{"clip", clip}});
    const Json byTrack = rig.run("audio.detectKey", {{"track", track}});

    CHECK(byFile.at("keys").at(0).at("key") == "A minor");
    CHECK(byClip.at("keys").at(0).at("key") == "A minor");
    CHECK(byTrack.at("keys").at(0).at("key") == "A minor");
    CHECK_THROWS_AS(rig.run("audio.detectKey"), AppError);
}
