#include <QCoreApplication>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/plugin_actions.hpp"
#include "emerick/app/plugin_catalog.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/track_rows.hpp"
#include "emerick/drummer/device.hpp"
#include "emerick/drummer/plugin.hpp"
#include "emerick/drummer/region.hpp"
#include "emerick/model/clip_edit.hpp"
#include "project_rig.hpp"

using namespace emerick;
using app::Json;

namespace {

constexpr core::Ticks kBar = 3840;

struct DrummerRig : app::test::ProjectRig {
    app::PluginCatalog catalog{{.cacheFolder = path("cache"),
                                .scanner = EMERICK_PLUGIN_SCANNER,
                                .folders = {},
                                .timeout = std::chrono::seconds(10)}};
    std::unique_ptr<drummer::Drummer> played;

    DrummerRig() {
        app::registerPluginActions(registry, nav, catalog);
        app::registerInstrumentActions(registry, *controller, nav, catalog);
        registry.setSetting(app::kClapFoldersSetting,
                            Json::array({app::bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
        played = drummer::registerWith(registry, *controller, nav);
    }

    [[nodiscard]] const model::Track& track(const Json& id) const {
        return *controller->project().track(model::TrackId{id.get<std::string>()});
    }

    [[nodiscard]] const model::MidiClip& clip(const Json& track, std::size_t index = 0) const {
        return std::get<model::MidiClip>(this->track(track).clips.at(index));
    }

    [[nodiscard]] std::string clipId(const Json& track, std::size_t index = 0) const {
        return clip(track, index).id.value;
    }

    [[nodiscard]] drummer::Settings settings(const Json& track, std::size_t index = 0) const {
        return drummer::settingsFromJson(clip(track, index).data, 0);
    }

    // The note-ons the engine plays on the track, at song ticks, as its track type renders it from the document.
    [[nodiscard]] std::vector<std::pair<core::Ticks, int>> engineNotes(const Json& id) const {
        const model::Document& document = controller->project().document();
        const engine::Track rendered = registry.trackType(drummer::kDrummerKind)
                                           ->toEngine(track(id), {.tempo = document.tempo, .document = &document});
        std::vector<std::pair<core::Ticks, int>> notes;
        for (const engine::MidiClip& clip : rendered.midiClips) {
            for (const engine::MidiEvent& event : clip.events) {
                if ((event.bytes[0] & 0xF0) == 0x90 && event.bytes[2] > 0) {
                    notes.emplace_back(clip.start + event.tick, event.bytes[1]);
                }
            }
        }
        std::ranges::sort(notes);
        return notes;
    }

    [[nodiscard]] static std::vector<std::pair<core::Ticks, int>> between(
        const std::vector<std::pair<core::Ticks, int>>& notes, core::Ticks from, core::Ticks to) {
        std::vector<std::pair<core::Ticks, int>> kept;
        std::ranges::copy_if(notes, std::back_inserter(kept),
                             [&](const auto& note) { return note.first >= from && note.first < to; });
        return kept;
    }
};

std::vector<char> fileBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST_CASE("add drummer track adds a Drummer with one 8-bar region and a Drums track that plays it, as one step") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const model::Track& drummer = rig.track(added.at("drummer"));
    const model::Track& drums = rig.track(added.at("drums"));
    CHECK(drummer.kind == drummer::kDrummerKind);
    REQUIRE(drummer.instrument);
    CHECK(drummer.instrument->pluginId == drummer::kDrummerPluginId);
    REQUIRE(drummer.clips.size() == 1);
    CHECK(model::clipStart(drummer.clips.front()) == 0);
    CHECK(model::clipEnd(drummer.clips.front()) == 8 * kBar);
    CHECK(rig.clip(added.at("drummer")).data.contains("seed"));
    CHECK(drums.midiIn.sourceTrack == drummer.id);
    REQUIRE(drums.instrument);
    CHECK(drums.instrument->pluginId == app::kGeneralMidiPluginId);
    CHECK_FALSE(rig.engineNotes(added.at("drummer")).empty());

    rig.run("project.undo");
    CHECK(rig.controller->project().document().tracks.empty());
}

TEST_CASE("a new region gets a fresh seed, and a copy and both halves of a split keep its seed") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const Json drummer = added.at("drummer");
    rig.run("drummer.addRegion", {{"at", 8 * kBar}, {"bars", 4}});
    CHECK(rig.settings(drummer, 0).seed != rig.settings(drummer, 1).seed);
    CHECK(model::clipEnd(rig.track(drummer).clips.at(1)) == 12 * kBar);
    rig.run("clip.duplicate", {{"clip", rig.clipId(drummer, 1)}, {"at", 16 * kBar}});
    CHECK(rig.settings(drummer, 2).seed == rig.settings(drummer, 1).seed);
    rig.run("clip.split", {{"clip", rig.clipId(drummer, 0)}, {"at", 4 * kBar}});
    const std::uint32_t first = rig.settings(drummer, 0).seed;
    for (std::size_t at = 0; at < rig.track(drummer).clips.size(); ++at) {
        if (model::clipStart(rig.track(drummer).clips.at(at)) == 4 * kBar) {
            CHECK(rig.settings(drummer, at).seed == first);
        }
    }
}

TEST_CASE("add drummer region places a region after the last one when the playhead sits in a region") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const Json region = rig.run("drummer.addRegion", {{"bars", 2}});
    CHECK(region.at("start") == 8 * kBar);
}

TEST_CASE("set drummer region changes what one region plays as one step, and refuses values out of range") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const std::string clip = rig.clipId(added.at("drummer"));
    const std::uint32_t seed = rig.settings(added.at("drummer")).seed;
    rig.run("drummer.setRegion", {{"clip", clip},
                                  {"style", "hiphop"},
                                  {"complexity", 0.8},
                                  {"rightHand", "ride"},
                                  {"feel", "double"},
                                  {"piece", "kick"},
                                  {"level", 0.5}});
    const drummer::Settings set = rig.settings(added.at("drummer"));
    CHECK(set.style == drummer::Style::Hiphop);
    CHECK(set.complexity == 0.8);
    CHECK(set.rightHand == drummer::RightHand::Ride);
    CHECK(set.feel == drummer::TimeFeel::Double);
    CHECK(set.pieces.at(drummer::index(drummer::KitPiece::Kick)).level == 0.5);
    CHECK(set.seed == seed);
    CHECK_THROWS_AS(rig.run("drummer.setRegion", {{"clip", clip}, {"complexity", 2.0}}), app::AppError);
    CHECK_THROWS_AS(rig.run("drummer.setRegion", {{"clip", clip}, {"style", "Polka"}}), app::AppError);
    CHECK_THROWS_AS(rig.run("drummer.setRegion", {{"clip", clip}, {"feel", "triple"}}), app::AppError);
    CHECK_THROWS_AS(rig.run("drummer.setRegion", {{"clip", clip}, {"level", 0.3}}), app::AppError);

    rig.run("drummer.regenerate", {{"clip", clip}});
    CHECK(rig.settings(added.at("drummer")).seed != seed);
    rig.run("project.undo");
    rig.run("project.undo");
    CHECK(rig.settings(added.at("drummer")).style == drummer::Style::Rock);
}

TEST_CASE("the engine plays a region as it stands right after an edit, with no turn of the event loop") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const auto before = rig.engineNotes(added.at("drummer"));
    rig.run("drummer.setRegion", {{"clip", rig.clipId(added.at("drummer"))}, {"style", "jazz"}, {"complexity", 0.9}});
    const auto after = rig.engineNotes(added.at("drummer"));
    CHECK(after != before);
    rig.run("clip.resize", {{"clip", rig.clipId(added.at("drummer"))}, {"length", 2 * kBar}});
    CHECK(rig.engineNotes(added.at("drummer")).back().first < 2 * kBar);
}

TEST_CASE("an export right after a region edit plays the edited region") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    rig.run("clip.resize", {{"clip", rig.clipId(added.at("drummer"))}, {"length", kBar}});
    const std::filesystem::path first = rig.path("first.wav");
    const std::filesystem::path second = rig.path("second.wav");
    rig.run("export.mix", {{"path", first.string()}});
    rig.run("drummer.setRegion", {{"clip", rig.clipId(added.at("drummer"))}, {"piece", "kick"}, {"on", false}});
    rig.run("export.mix", {{"path", second.string()}});
    CHECK(fileBytes(first) != fileBytes(second));
}

TEST_CASE("a saved project plays its edited regions when it opens again") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    rig.run("drummer.setRegion", {{"clip", rig.clipId(added.at("drummer"))}, {"style", "funk"}, {"seed", 42}});
    const auto played = rig.engineNotes(added.at("drummer"));
    const std::string bundle = rig.path("Groove.erk").string();
    rig.run("project.saveAs", {{"path", bundle}});
    rig.run("project.open", {{"path", bundle}});
    CHECK(rig.settings(added.at("drummer")).seed == 42);
    CHECK(rig.engineNotes(added.at("drummer")) == played);
}

TEST_CASE("a later region cuts an earlier one it overlaps, so only one plays at a time") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    rig.run("drummer.addRegion", {{"at", 4 * kBar}, {"bars", 4}});
    rig.run("drummer.setRegion", {{"clip", rig.clipId(added.at("drummer"), 1)}, {"piece", "kick"}, {"on", false}});
    const auto notes = rig.engineNotes(added.at("drummer"));
    CHECK(std::ranges::none_of(DrummerRig::between(notes, (4 * kBar) + 120, 8 * kBar),
                               [](const auto& note) { return note.second == 36; }));
    CHECK(std::ranges::any_of(DrummerRig::between(notes, 0, 4 * kBar),
                              [](const auto& note) { return note.second == 36; }));
}

TEST_CASE("drummer region lists what the selected region plays, and nothing for another track") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const std::string clip = rig.clipId(added.at("drummer"));
    const Json info = rig.run("drummer.region", {{"clip", clip}});
    CHECK(info.at("settings").at("style") == "rock");
    CHECK(info.at("styles").size() == drummer::kStyleCount);
    CHECK(info.at("rightHands").at(2).at("name") == "ride");
    CHECK(info.at("feels").at(1).at("name") == "half");
    CHECK(rig.run("drummer.region", {{"clip", clip}, {"track", added.at("drums")}}).empty());
}

TEST_CASE("converting either of two regions in a row keeps what both play") {
    for (const std::size_t converted : {0U, 1U}) {
        CAPTURE(converted);
        DrummerRig rig;
        const Json added = rig.run("drummer.add");
        const Json drummer = added.at("drummer");
        rig.run("clip.resize", {{"clip", rig.clipId(drummer)}, {"length", 4 * kBar}});
        rig.run("drummer.addRegion", {{"at", 4 * kBar}, {"bars", 4}});
        const auto before = rig.engineNotes(drummer);
        rig.run("drummer.toMidi", {{"clip", rig.clipId(drummer, converted)}});
        CHECK(rig.clip(drummer, converted).data.is_null());
        CHECK_FALSE(rig.clip(drummer, converted).notes.empty());
        CHECK(rig.clip(drummer, 1 - converted).data.is_object());
        CHECK(rig.engineNotes(drummer) == before);
        rig.run("project.undo");
        CHECK(rig.clip(drummer, converted).data.is_object());
    }
}

TEST_CASE("convert drummer to MIDI takes the track param over a selection, and a selection across drummers") {
    DrummerRig rig;
    const Json first = rig.run("drummer.add");
    const Json second = rig.run("drummer.add");
    rig.nav.setSelectedClips({QString::fromStdString(rig.clipId(second.at("drummer")))});
    rig.run("drummer.toMidi", {{"track", first.at("drummer")}});
    CHECK(rig.clip(first.at("drummer")).data.is_null());
    CHECK(rig.clip(second.at("drummer")).data.is_object());
    rig.run("project.undo");
    rig.nav.setSelectedClips({QString::fromStdString(rig.clipId(first.at("drummer"))),
                              QString::fromStdString(rig.clipId(second.at("drummer")))});
    rig.run("drummer.toMidi");
    CHECK(rig.clip(first.at("drummer")).data.is_null());
    CHECK(rig.clip(second.at("drummer")).data.is_null());
}

TEST_CASE(
    "menus show the drummer actions only on drummer regions, and convert with nothing selected on the one drummer") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    const std::string keys = rig.run("track.addMidi").at("id");
    const std::string plain = rig.run("midi.addClip", {{"track", keys}, {"at", 0}, {"length", kBar}}).at("id");
    const auto shows = [&](const char* id, const QVariantMap& params = {}) {
        return rig.registry.appliesTo(id, params);
    };

    rig.nav.setSelectedClips({QString::fromStdString(plain)});
    for (const char* id : {"drummer.setRegion", "drummer.regenerate", "drummer.toMidi"}) {
        CAPTURE(id);
        CHECK_FALSE(shows(id));
    }
    rig.nav.setSelectedClips({QString::fromStdString(rig.clipId(added.at("drummer")))});
    for (const char* id : {"drummer.setRegion", "drummer.regenerate", "drummer.toMidi"}) {
        CAPTURE(id);
        CHECK(shows(id));
    }
    CHECK_FALSE(shows("drummer.toMidi", {{"track", QString::fromStdString(keys)}}));

    rig.nav.setSelectedClips({});
    CHECK(shows("drummer.toMidi"));
    rig.run("drummer.add");
    rig.nav.setSelectedClips({});
    CHECK_FALSE(shows("drummer.toMidi"));
}

TEST_CASE("convert drummer to MIDI needs a drummer with regions") {
    DrummerRig rig;
    CHECK_THROWS_AS(rig.run("drummer.toMidi"), app::AppError);
    const Json added = rig.run("drummer.add");
    rig.run("drummer.toMidi");
    CHECK_THROWS_AS(rig.run("drummer.toMidi", {{"track", added.at("drummer")}}), app::AppError);
}

TEST_CASE("a Drummer whose bundle lacks its pattern library shows why on its track") {
    DrummerRig rig;
    const Json added = rig.run("drummer.add");
    app::editTrack(*rig.controller, model::TrackId{added.at("drummer").get<std::string>()}, "move bundle",
                   [&](model::Track& track) { track.instrument->bundle = rig.path("Missing.clap"); });
    std::vector<engine::SessionError> warnings;
    for (const app::DocumentWarnings& source : rig.registry.warnings()) {
        std::ranges::move(source(rig.controller->project().document()), std::back_inserter(warnings));
    }
    CHECK(std::ranges::any_of(warnings, [&](const engine::SessionError& warning) {
        return warning.trackId == added.at("drummer").get<std::string>() && warning.message.contains("pattern library");
    }));
}
