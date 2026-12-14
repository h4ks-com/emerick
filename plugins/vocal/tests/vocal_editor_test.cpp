#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <ranges>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include "emerick/app/voices.hpp"
#include "emerick/vocal/editor.hpp"
#include "emerick/vocal/guide_singer.hpp"
#include "emerick/vocal/plugin.hpp"
#include "project_rig.hpp"

using namespace emerick;
using app::Json;
using vocal::PitchPoint;

namespace {

constexpr core::Ticks kBar = 3840;
constexpr core::Ticks kBeat = 960;

struct EditorRig : app::test::ProjectRig {
    std::unique_ptr<app::Voices> voices = app::registerVoices(registry, nav, path("voices"));
    std::unique_ptr<vocal::Renders> renders = vocal::registerWith(
        registry, *controller, nav, *voices, [](const app::Voice&) { return vocal::guideSinger(); }, path("vocal"));
    Json added = run("vocal.add");

    [[nodiscard]] const model::MidiClip& clip() const {
        const model::Track& track = *controller->project().track(model::TrackId{added.at("track").get<std::string>()});
        return std::get<model::MidiClip>(track.clips.front());
    }

    // Adds notes as {start, pitch, lyric}, each a beat long, and returns their ids in the order given.
    std::vector<std::string> addNotes(const std::vector<std::tuple<core::Ticks, int, std::string>>& notes) const {
        Json list = Json::array();
        for (const auto& [start, pitch, lyric] : notes) {
            list.push_back({{"pitch", pitch}, {"start", start}, {"length", kBeat}, {"lyric", lyric}});
        }
        return run("midi.addNote", {{"clip", added.at("clip")}, {"notes", list}}).at("notes") |
               std::views::transform([](const Json& note) { return note.at("id").get<std::string>(); }) |
               std::ranges::to<std::vector>();
    }

    [[nodiscard]] std::vector<std::string> lyrics() const {
        return vocal::notesInSingingOrder(clip().notes) | std::views::transform(&model::Note::lyric) |
               std::ranges::to<std::vector>();
    }
};

model::Note note(core::Ticks start, core::Ticks length, int pitch) {
    return {.id = model::NoteId::make(),
            .pitch = pitch,
            .velocity = 100,
            .start = start,
            .length = length,
            .channel = 1,
            .lyric = {}};
}

}  // namespace

TEST_CASE("lyrics split at spaces, and a hyphenated word sings whole on its first note with + after") {
    CHECK(vocal::lyricsOf("la  li\nlo") == std::vector<std::string>{"la", "li", "lo"});
    CHECK(vocal::lyricsOf("hel-lo world") == std::vector<std::string>{"hello", "+", "world"});
    CHECK(vocal::lyricsOf("a-ma-zing") == std::vector<std::string>{"amazing", "+", "+"});
    CHECK(vocal::lyricsOf("la +~ - +") == std::vector<std::string>{"la", "+~", "-", "+"});
    CHECK(vocal::lyricsOf(" -- ").empty());
}

TEST_CASE("chinese words sing a character per note, and japanese words a mora per note") {
    CHECK(vocal::lyricsOf("我爱你 月亮", "zh") == std::vector<std::string>{"我", "爱", "你", "月", "亮"});
    CHECK(vocal::lyricsOf("今日は 夜", "ja") == std::vector<std::string>{"今日は", "+", "+", "夜", "+"});
    CHECK(vocal::lyricsOf("かぜ か") == std::vector<std::string>{"かぜ", "+", "か"});
    CHECK(vocal::lyricsOf("今-日", "ja") == std::vector<std::string>{"今日", "+"});
    CHECK(vocal::lyricsOf("今日 月亮") == std::vector<std::string>{"今日", "月亮"});
}

TEST_CASE("っ sings on the note before, and punctuation takes no note") {
    CHECK(vocal::lyricsOf("ちょっと") == std::vector<std::string>{"ちょっと", "+"});
    CHECK(vocal::lyricsOf("今日は。", "ja") == std::vector<std::string>{"今日は。", "+", "+"});
    CHECK(vocal::lyricsOf("月亮。", "zh") == std::vector<std::string>{"月", "亮"});
}

TEST_CASE("type lyrics spreads chinese characters over the notes of a track that sings zh") {
    EditorRig rig;
    rig.addNotes({{0, 60, ""}, {kBeat, 62, ""}, {2 * kBeat, 64, ""}});
    rig.controller->project().editTrack(model::TrackId{rig.added.at("track").get<std::string>()}, "sing zh",
                                        [](model::Track& track) { track.data["language"] = "zh"; });
    rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"text", "月亮 我"}});
    CHECK(rig.lyrics() == std::vector<std::string>{"月", "亮", "我"});
}

TEST_CASE("spell lyrics reads text in a language as the singer does") {
    EditorRig rig;
    CHECK(rig.run("vocal.spell", {{"text", "我爱你 月亮"}, {"language", "zh"}}).at("text") == "wo ai ni yue liang");
    CHECK(rig.run("vocal.spell", {{"text", "[chorus]\n今日は 夜の向こう 続き"}, {"language", "ja"}}).at("text") ==
          "[chorus]\nきょおわ よるのむこお つずき");
    CHECK(rig.run("vocal.spell", {{"text", "hold me"}, {"language", "en"}}).at("text") == "hold me");
}

TEST_CASE("a bracketed group of phonemes stays one lyric, hyphens and spaces included") {
    CHECK(vocal::lyricsOf("la [hh ow l d] hel-lo [en/aa-n]") ==
          std::vector<std::string>{"la", "[hh ow l d]", "hello", "+", "[en/aa-n]"});
}

TEST_CASE("an unclosed bracket keeps the words after it apart") {
    const std::vector<std::string> lyrics = vocal::lyricsOf("[hold on there");
    REQUIRE(lyrics.size() == 3);
    CHECK(lyrics[1] == "on");
    CHECK(lyrics[2] == "there");
}

TEST_CASE("type lyrics writes a bracketed group of phonemes onto one note") {
    EditorRig rig;
    rig.addNotes({{0, 60, ""}, {kBeat, 62, ""}});
    rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"text", "[hh ow l d] on"}});
    CHECK(rig.lyrics() == std::vector<std::string>{"[hh ow l d]", "on"});
}

TEST_CASE("type lyrics writes the words onto the clip's notes in time order as one undo step") {
    EditorRig rig;
    rig.addNotes({{2 * kBeat, 60, ""}, {0, 64, ""}, {kBeat, 62, ""}});
    rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"text", "hel-lo you"}});
    CHECK(rig.lyrics() == std::vector<std::string>{"hello", "+", "you"});

    rig.run("project.undo");
    CHECK(rig.lyrics() == std::vector<std::string>{"", "", ""});
}

TEST_CASE("type lyrics leaves later notes as they are when the text runs out, and lists leftover words") {
    EditorRig rig;
    rig.addNotes({{0, 60, "a"}, {kBeat, 62, "b"}, {2 * kBeat, 64, "c"}});
    const Json fewer = rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"text", "la"}});
    CHECK(rig.lyrics() == std::vector<std::string>{"la", "b", "c"});
    CHECK(fewer.at("written") == 1);
    CHECK(fewer.at("unused").empty());

    const Json more = rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"text", "do re mi fa so"}});
    CHECK(rig.lyrics() == std::vector<std::string>{"do", "re", "mi"});
    CHECK(more.at("unused") == Json{"fa", "so"});
    CHECK_THROWS_AS(rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"text", "  "}}), app::AppError);
}

TEST_CASE("type lyrics writes only the selected notes when notes are chosen") {
    EditorRig rig;
    const std::vector<std::string> ids = rig.addNotes({{0, 60, "a"}, {kBeat, 62, "b"}, {2 * kBeat, 64, "c"}});
    rig.run("vocal.setLyrics", {{"clip", rig.added.at("clip")}, {"notes", {ids[2], ids[1]}}, {"text", "x y z"}});
    CHECK(rig.lyrics() == std::vector<std::string>{"a", "x", "y"});
}

TEST_CASE("a drawn path becomes cents from the note under each point, skipping points between notes") {
    const std::vector<model::Note> notes{note(0, 100, 60), note(200, 100, 62), note(200, 100, 70)};
    const std::vector<PitchPoint> offset = vocal::pathOffset({{.tick = 10, .note = 60.5},
                                                              {.tick = 150, .note = 61.0},
                                                              {.tick = 210, .note = 61.0},
                                                              {.tick = 10, .note = 59.0},
                                                              {.tick = 220, .note = 100.0}},
                                                             notes);
    REQUIRE(offset.size() == 3);
    CHECK(offset[0].tick == 10);
    CHECK(offset[0].cents == Catch::Approx(-100.0));
    CHECK(offset[1].tick == 210);
    CHECK(offset[1].cents == Catch::Approx(-100.0));
    CHECK(offset[2].tick == 220);
    CHECK(offset[2].cents == Catch::Approx(vocal::kMaxPitchCents));
}

TEST_CASE("a drawn curve replaces the points over its range and keeps the offset on both sides") {
    const std::vector<PitchPoint> existing{
        {.tick = 0, .cents = 0}, {.tick = 100, .cents = 50}, {.tick = 300, .cents = 50}};
    const std::vector<PitchPoint> merged =
        vocal::mergePitchPoints(existing, {{.tick = 150, .cents = -20}, {.tick = 200, .cents = 10}});
    CHECK(vocal::centsAt(merged, 50) == Catch::Approx(25.0));
    CHECK(vocal::centsAt(merged, 149) == Catch::Approx(50.0));
    CHECK(vocal::centsAt(merged, 150) == Catch::Approx(-20.0));
    CHECK(vocal::centsAt(merged, 200) == Catch::Approx(10.0));
    CHECK(vocal::centsAt(merged, 201) == Catch::Approx(50.0));
    CHECK(vocal::centsAt(merged, 300) == Catch::Approx(50.0));
    CHECK(std::ranges::is_sorted(merged, {}, &PitchPoint::tick));

    const std::vector<PitchPoint> alone = vocal::mergePitchPoints({}, {{.tick = 100, .cents = 30}});
    CHECK(vocal::centsAt(alone, 0) == 0.0);
    CHECK(vocal::centsAt(alone, 100) == Catch::Approx(30.0));
    CHECK(vocal::centsAt(alone, 500) == 0.0);
}

TEST_CASE("erasing a range flattens the offset there and keeps it outside, and erasing all of it leaves no curve") {
    const std::vector<PitchPoint> existing{{.tick = 0, .cents = 40}, {.tick = 400, .cents = 40}};
    const std::vector<PitchPoint> erased = vocal::erasePitchPoints(existing, 300, 100);
    CHECK(vocal::centsAt(erased, 99) == Catch::Approx(40.0));
    CHECK(vocal::centsAt(erased, 200) == 0.0);
    CHECK(vocal::centsAt(erased, 301) == Catch::Approx(40.0));
    CHECK(vocal::erasePitchPoints({{.tick = 100, .cents = 0}}, 0, 50).empty());
}

TEST_CASE("set pitch offset with a path merges into the clip's curve, and clearing a range edits only that range") {
    EditorRig rig;
    rig.addNotes({{0, 60, "la"}, {kBeat, 62, "li"}});
    const Json clip = rig.added.at("clip");
    rig.run("vocal.setPitchOffset", {{"clip", clip}, {"points", {{{"tick", 0}, {"cents", 30}}}}});
    rig.run(
        "vocal.setPitchOffset",
        {{"clip", clip}, {"path", {{{"tick", kBeat + 100}, {"note", 62.5}}, {{"tick", kBeat + 200}, {"note", 62.5}}}}});
    std::vector<PitchPoint> points = vocal::pitchPointsOf(rig.clip());
    CHECK(vocal::centsAt(points, 0) == Catch::Approx(30.0));
    CHECK(vocal::centsAt(points, kBeat + 150) == Catch::Approx(50.0));
    CHECK(vocal::centsAt(points, kBeat + 300) == Catch::Approx(30.0));

    rig.run("vocal.clearPitchOffset", {{"clip", clip}, {"from", kBeat}, {"to", kBeat + 500}});
    points = vocal::pitchPointsOf(rig.clip());
    CHECK(vocal::centsAt(points, kBeat + 150) == 0.0);
    CHECK(vocal::centsAt(points, 0) == Catch::Approx(30.0));

    rig.run("project.undo");
    CHECK(vocal::centsAt(vocal::pitchPointsOf(rig.clip()), kBeat + 150) == Catch::Approx(50.0));
    CHECK_THROWS_AS(rig.run("vocal.clearPitchOffset", {{"clip", clip}, {"from", 0}}), app::AppError);
}

TEST_CASE("the clip menu clears the pitch offset of every selected vocal clip and hides it on other clips") {
    EditorRig rig;
    rig.addNotes({{0, 60, "la"}});
    const std::string first = rig.added.at("clip");
    const std::string second =
        rig.run("midi.addClip", {{"track", rig.added.at("track")}, {"at", 2 * kBar}, {"length", kBar}}).at("id");
    for (const std::string& clip : {first, second}) {
        rig.run("vocal.setPitchOffset", {{"clip", clip}, {"points", {{{"tick", 0}, {"cents", 30}}}}});
    }
    const std::string keys = rig.run("track.addMidi").at("id");
    const std::string plain = rig.run("midi.addClip", {{"track", keys}, {"at", 0}, {"length", kBar}}).at("id");
    const auto pointsOf = [&](const std::string& id) {
        return vocal::pitchPointsOf(
            std::get<model::MidiClip>(*rig.controller->project().findClip(model::ClipId{id})->clip));
    };

    rig.nav.setSelectedClips({QString::fromStdString(plain)});
    CHECK_FALSE(rig.registry.appliesTo("vocal.clearPitchOffset", {}));
    rig.nav.setSelectedClips({QString::fromStdString(first), QString::fromStdString(second)});
    REQUIRE(rig.registry.appliesTo("vocal.clearPitchOffset", {}));
    rig.run("vocal.clearPitchOffset");
    CHECK(pointsOf(first).empty());
    CHECK(pointsOf(second).empty());
    CHECK(rig.controller->project().undoName() == "clear pitch offset");
    rig.run("project.undo");
    CHECK_FALSE(pointsOf(first).empty());
    CHECK_FALSE(pointsOf(second).empty());
}

TEST_CASE("play phrase plays from the start of the phrase under the playhead, or under the selected notes") {
    EditorRig rig;
    const std::vector<std::string> ids = rig.addNotes({{kBar, 60, "la"}, {3 * kBar, 62, "li"}});
    const Json phrases = rig.run("vocal.status").at("tracks").at(0).at("phrases");
    REQUIRE(phrases.size() == 2);

    rig.controller->locate(kBar + kBeat / 2);
    Json played = rig.run("vocal.playPhrase");
    CHECK(played.at("phrase").at("start") == phrases[0].at("start"));
    CHECK(rig.controller->positionTicks() >= phrases[0].at("start").get<core::Ticks>());
    CHECK(rig.controller->playing());
    rig.run("transport.stop");

    rig.nav.setPianoRollClip(QString::fromStdString(rig.added.at("clip").get<std::string>()));
    rig.nav.setSelectedNotes({QString::fromStdString(ids[1])});
    played = rig.run("vocal.playPhrase");
    CHECK(played.at("phrase").at("start") == phrases[1].at("start"));
    rig.run("transport.stop");
}
