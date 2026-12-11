#include <QObject>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/voices.hpp"
#include "emerick/vocal/plugin.hpp"
#include "project_rig.hpp"

using namespace emerick;
using app::Json;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr core::Ticks kBar = 3840;
constexpr core::Ticks kBeat = 960;
constexpr float kSung = 0.25F;

// What every fake singer of a rig was asked to sing, and whether it holds each phrase until released.
struct SingerLog {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<vocal::Phrase> calls;
    std::vector<vocal::Phrase> stopped;
    bool hold = false;
    std::string failure;
    std::string voiceFailure;
    std::vector<std::string> notices;

    void release() {
        {
            const std::scoped_lock lock(mutex);
            hold = false;
        }
        changed.notify_all();
    }

    std::size_t callCount() {
        const std::scoped_lock lock(mutex);
        return calls.size();
    }
};

class FakeSinger final : public vocal::Singer {
public:
    // A plain voice lists no languages and takes no expression.
    FakeSinger(std::shared_ptr<SingerLog> log, bool plain) : log_(std::move(log)), plain_(plain) {}

    [[nodiscard]] std::optional<vocal::SungPhrase> sing(const vocal::Phrase& phrase,
                                                        const std::atomic<bool>& stop) override {
        std::unique_lock lock(log_->mutex);
        log_->calls.push_back(phrase);
        while (log_->hold && !stop) {
            log_->changed.wait_for(lock, std::chrono::milliseconds{5});
        }
        if (stop) {
            log_->stopped.push_back(phrase);
            return std::nullopt;
        }
        if (!log_->failure.empty()) {
            throw vocal::SingError(log_->failure);
        }
        const auto frames = static_cast<std::size_t>(phrase.length * phrase.sampleRate);
        return vocal::SungPhrase{.samples = std::vector<float>(frames, kSung),
                                 .sampleRate = phrase.sampleRate,
                                 .pitch = std::vector<double>(frames / 220, 60.0),
                                 .phonemes = {{.phoneme = "l", .start = 0.2, .length = 0.05}},
                                 .notices = log_->notices};
    }

    [[nodiscard]] std::string version() const override { return "fake-1"; }
    [[nodiscard]] std::vector<std::string> languages() const override {
        return plain_ ? std::vector<std::string>{} : std::vector<std::string>{"en", "ja"};
    }
    [[nodiscard]] std::string defaultLanguage() const override { return plain_ ? std::string{} : "ja"; }
    [[nodiscard]] std::vector<std::string> speakers() const override { return {"Root", "Nectar"}; }
    [[nodiscard]] std::vector<std::string> expressionFields() const override {
        return plain_ ? std::vector<std::string>{} : std::vector<std::string>{"gender", "velocity", "energy"};
    }

private:
    std::shared_ptr<SingerLog> log_;
    bool plain_;
};

struct VocalRig : app::test::ProjectRig {
    std::shared_ptr<SingerLog> log = std::make_shared<SingerLog>();
    std::unique_ptr<app::Voices> voices;
    std::unique_ptr<vocal::Renders> renders;

    explicit VocalRig(std::optional<std::filesystem::path> cache = std::nullopt, bool tetoConfigsInSubfolder = false) {
        if (tetoConfigsInSubfolder) {
            std::filesystem::create_directories(path("voices") / "teto" / "configs");
            std::filesystem::create_directories(path("voices") / "teto" / "files");
            std::ofstream(path("voices") / "teto" / "configs" / "dsconfig.yaml") << "acoustic: ../files/model.onnx\n";
            std::ofstream(path("voices") / "teto" / "files" / "model.onnx") << "model";
        } else {
            std::filesystem::create_directories(path("voices") / "teto");
            std::ofstream(path("voices") / "teto" / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
        }
        std::filesystem::create_directories(path("voices") / "zeta");
        std::ofstream(path("voices") / "zeta" / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
        voices = app::registerVoices(registry, nav, path("voices"));
        renders = vocal::registerWith(
            registry, *controller, nav, *voices,
            [log = log](const app::Voice& voice) {
                if (!log->voiceFailure.empty()) {
                    throw vocal::SingError(log->voiceFailure);
                }
                return std::make_unique<FakeSinger>(log, voice.id == "zeta");
            },
            cache.value_or(path("vocal")));
    }

    ~VocalRig() { log->release(); }
    VocalRig(const VocalRig&) = delete;
    VocalRig& operator=(const VocalRig&) = delete;
    VocalRig(VocalRig&&) = delete;
    VocalRig& operator=(VocalRig&&) = delete;

    [[nodiscard]] const model::Track& track(const Json& id) const {
        return *controller->project().track(model::TrackId{id.get<std::string>()});
    }

    // Adds notes of a beat each, as {bar from 0, pitch, lyric}, to the clip as one undo step.
    Json addNotes(const Json& clip, const std::vector<std::tuple<int, int, std::string>>& notes) const {
        Json list = Json::array();
        for (const auto& [bar, pitch, lyric] : notes) {
            list.push_back({{"pitch", pitch}, {"start", bar * kBar}, {"length", kBeat}, {"lyric", lyric}});
        }
        return run("midi.addNote", {{"clip", clip}, {"notes", list}});
    }

    [[nodiscard]] Json status(const Json& track) const {
        return run("vocal.status", {{"track", track}}).at("tracks").at(0);
    }

    [[nodiscard]] engine::Track engineTrack(const Json& id) const {
        const model::Document& document = controller->project().document();
        return registry.trackType(vocal::kVocalKind)
            ->toEngine(track(id), {.tempo = document.tempo, .folder = controller->folder(), .document = &document});
    }

    bool waitUntilReady(const Json& track) const {
        return processUntil([&] { return status(track).at("ready") == status(track).at("total"); }, 5000);
    }
};

std::vector<int> pitchesOf(const std::vector<vocal::Phrase>& phrases) {
    return phrases | std::views::transform([](const vocal::Phrase& phrase) { return phrase.notes.front().pitch; }) |
           std::ranges::to<std::vector>();
}

float firstSample(const std::filesystem::path& file) { return app::readAudio(file).channels.at(0).at(0); }

}  // namespace

TEST_CASE("add vocal track adds a Vocal track with the first voice and an empty 4-bar clip, as one undo step") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    const model::Track& track = rig.track(added.at("track"));
    CHECK(track.kind == vocal::kVocalKind);
    CHECK(track.data.at("voice") == "teto");
    CHECK_FALSE(track.audioOut.deviceId.empty());
    REQUIRE(track.clips.size() == 1);
    const auto& clip = std::get<model::MidiClip>(track.clips.front());
    CHECK(added.at("clip") == clip.id.value);
    CHECK(clip.length == 4 * kBar);
    CHECK(clip.notes.empty());
    CHECK_THAT(added.at("message").get<std::string>(), ContainsSubstring("lyrics"));
    CHECK(rig.status(added.at("track")).at("total") == 0);
    CHECK(rig.status(added.at("track")).at("languages") == Json::array({"en", "ja"}));

    rig.run("project.undo");
    CHECK(rig.controller->project().document().tracks.empty());
}

TEST_CASE("notes with lyrics sing as phrases split at rests") {
    VocalRig rig;
    rig.log->hold = true;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}, {2, 62, "li"}});
    rig.run("midi.addNote",
            {{"clip", added.at("clip")}, {"pitch", 64}, {"start", kBeat}, {"length", kBeat}, {"lyric", "lo"}});
    const Json status = rig.status(added.at("track"));
    REQUIRE(status.at("total") == 2);
    CHECK(status.at("phrases")[0].at("start") == 0);
    CHECK(status.at("phrases")[1].at("start") == 2 * kBar - 384);
    CHECK(status.at("rendering") == true);

    const Json phrases = rig.run("vocal.phrases", {{"track", added.at("track")}}).at("phrases");
    REQUIRE(phrases[0].at("notes").size() == 2);
    CHECK(phrases[0].at("notes")[1].at("lyric") == "lo");
    CHECK(phrases[0].at("notes")[1].at("tick") == kBeat);
    CHECK(phrases[0].at("pitch")[0][0].at("note") == Catch::Approx(60.0));
    CHECK(phrases[1].at("notes")[0].at("lyric") == "li");
}

TEST_CASE("a vocal track plays the guide until its render is ready, then the render") {
    VocalRig rig;
    rig.log->hold = true;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}});
    CHECK(processUntil([&] { return rig.log->callCount() == 1; }));
    engine::Track played = rig.engineTrack(added.at("track"));
    REQUIRE(played.audioClips.size() == 1);
    CHECK(played.kind == engine::TrackKind::audio);
    CHECK(played.audioIn.deviceId.empty());
    CHECK(firstSample(played.audioClips[0].path) != kSung);
    CHECK(rig.status(added.at("track")).at("phrases")[0].at("state") == "rendering");

    int changes = 0;
    QObject::connect(rig.controller.get(), &app::ProjectController::projectChanged, [&] { ++changes; });
    rig.log->release();
    REQUIRE(rig.waitUntilReady(added.at("track")));
    CHECK(processUntil([&] { return changes > 0; }));
    played = rig.engineTrack(added.at("track"));
    REQUIRE(played.audioClips.size() == 1);
    CHECK(firstSample(played.audioClips[0].path) == kSung);
    CHECK(played.audioClips[0].start == 0);
    CHECK(rig.status(added.at("track")).at("rendering") == false);
}

TEST_CASE("a vocal track plays through its inserts, sends and output bus") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    const std::string verb = rig.run("track.addBus", {{"name", "Verb"}}).at("id");
    const std::string group = rig.run("track.addBus", {{"name", "Group"}}).at("id");
    const std::string compressor =
        rig.run("insert.add", {{"track", added.at("track")}, {"type", "compressor"}}).at("id");
    rig.run("send.add", {{"track", added.at("track")}, {"bus", verb}, {"db", -6.0}});
    rig.run("track.setOutputBus", {{"track", added.at("track")}, {"bus", group}});

    const engine::Track played = rig.engineTrack(added.at("track"));
    REQUIRE(played.inserts.size() == 1);
    CHECK(played.inserts[0].id == compressor);
    REQUIRE(played.sends.size() == 1);
    CHECK(played.sends[0].bus == verb);
    CHECK(played.outputBus == group);
}

TEST_CASE("editing a note renders only its phrase again and stops the stale render") {
    VocalRig rig;
    rig.log->hold = true;
    const Json added = rig.run("vocal.add");
    const Json notes = rig.addNotes(added.at("clip"), {{0, 60, "la"}, {2, 70, "li"}}).at("notes");
    REQUIRE(processUntil([&] { return rig.log->callCount() == 1; }));
    CHECK(pitchesOf(rig.log->calls) == std::vector{60});

    rig.run("midi.moveNotes", {{"clip", added.at("clip")}, {"notes", {notes[0].at("id")}}, {"pitch", 2}});
    REQUIRE(processUntil([&] { return rig.log->callCount() == 2; }));
    rig.log->release();
    REQUIRE(rig.waitUntilReady(added.at("track")));
    const std::scoped_lock lock(rig.log->mutex);
    CHECK(pitchesOf(rig.log->stopped) == std::vector{60});
    CHECK(pitchesOf(rig.log->calls) == std::vector{60, 62, 70});
}

TEST_CASE("the phrase at the playhead renders first, then the ones ahead, then the ones behind") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.controller->locate(2 * kBar);
    rig.addNotes(added.at("clip"), {{0, 60, "la"}, {2, 62, "li"}, {3, 64, "lo"}});
    REQUIRE(rig.waitUntilReady(added.at("track")));
    const std::scoped_lock lock(rig.log->mutex);
    CHECK(pitchesOf(rig.log->calls) == std::vector{62, 64, 60});
}

TEST_CASE("a phrase rendered before plays from the cache without singing it again") {
    VocalRig first;
    const Json added = first.run("vocal.add");
    first.addNotes(added.at("clip"), {{0, 60, "la"}});
    REQUIRE(first.waitUntilReady(added.at("track")));
    CHECK(first.log->callCount() == 1);

    VocalRig second(first.path("vocal"));
    std::ofstream(second.path("voices") / "teto" / ".DS_Store") << "folder view";
    const Json again = second.run("vocal.add");
    second.addNotes(again.at("clip"), {{0, 60, "la"}});
    CHECK(second.status(again.at("track")).at("phrases")[0].at("state") == "ready");
    CHECK(firstSample(second.engineTrack(again.at("track")).audioClips.at(0).path) == kSung);
    second.run("project.waitReady");
    CHECK(second.log->callCount() == 0);
}

TEST_CASE("a render of a voice whose files changed on disk renders again") {
    VocalRig first;
    const Json added = first.run("vocal.add");
    first.addNotes(added.at("clip"), {{0, 60, "la"}});
    REQUIRE(first.waitUntilReady(added.at("track")));

    VocalRig second(first.path("vocal"));
    std::ofstream(second.path("voices") / "teto" / "oto.ini") << "a.wav=a,10,0,0,0,0\n";
    const Json again = second.run("vocal.add");
    second.addNotes(again.at("clip"), {{0, 60, "la"}});
    REQUIRE(second.waitUntilReady(again.at("track")));
    CHECK(second.log->callCount() == 1);
}

TEST_CASE("a render of a voice whose files beside its configs changed renders again") {
    VocalRig first(std::nullopt, true);
    const Json added = first.run("vocal.add");
    first.addNotes(added.at("clip"), {{0, 60, "la"}});
    REQUIRE(first.waitUntilReady(added.at("track")));

    VocalRig second(first.path("vocal"), true);
    std::ofstream(second.path("voices") / "teto" / "files" / "model.onnx") << "a bigger model";
    const Json again = second.run("vocal.add");
    second.addNotes(again.at("clip"), {{0, 60, "la"}});
    REQUIRE(second.waitUntilReady(again.at("track")));
    CHECK(second.log->callCount() == 1);
}

TEST_CASE("resetting the language and speaker of a voice that cannot open still saves") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.run("vocal.setVoice",
            {{"track", added.at("track")}, {"voice", "teto"}, {"speaker", "Nectar"}, {"language", "en"}});
    rig.log->voiceFailure = "its vocoder is not installed";
    rig.voices->rescan();
    const Json set =
        rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "teto"}, {"speaker", ""}, {"language", ""}})
            .at("tracks")
            .at(0);
    CHECK(set.at("language") == "");
    CHECK(set.at("speaker") == "");
}

TEST_CASE("a voice that could not sing sings once the installed voices change") {
    VocalRig rig;
    rig.log->voiceFailure = "its vocoder is not installed";
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}});
    CHECK_THAT(rig.status(added.at("track")).at("voiceError").get<std::string>(),
               ContainsSubstring("its vocoder is not installed"));

    rig.log->voiceFailure.clear();
    rig.voices->rescan();
    CHECK_FALSE(rig.status(added.at("track")).contains("voiceError"));
    CHECK(rig.waitUntilReady(added.at("track")));
}

TEST_CASE("a clip's pitch offset points reach the singer between them, and clearing them sings without") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}});
    REQUIRE(rig.waitUntilReady(added.at("track")));
    rig.run("vocal.setPitchOffset",
            {{"clip", added.at("clip")}, {"points", {{{"tick", 0}, {"cents", 0}}, {{"tick", kBeat}, {"cents", 100}}}}});
    REQUIRE(rig.waitUntilReady(added.at("track")));
    {
        const std::scoped_lock lock(rig.log->mutex);
        REQUIRE(rig.log->calls.size() == 2);
        const std::vector<double>& offset = rig.log->calls[1].pitchOffset;
        REQUIRE(offset.size() > 150);
        CHECK(offset[50] == Catch::Approx(50.0).margin(1.0));
        CHECK(offset[100] == Catch::Approx(100.0));
        CHECK(offset[150] == Catch::Approx(100.0));
    }
    const auto& clip = std::get<model::MidiClip>(rig.track(added.at("track")).clips.front());
    CHECK(clip.data.at("pitchOffset").size() == 2);

    rig.run("project.undo");
    CHECK(std::get<model::MidiClip>(rig.track(added.at("track")).clips.front()).data.is_null());
    rig.run("project.redo");
    rig.run("vocal.clearPitchOffset", {{"clip", added.at("clip")}});
    CHECK(std::get<model::MidiClip>(rig.track(added.at("track")).clips.front()).data.is_null());
    CHECK(rig.status(added.at("track")).at("phrases")[0].at("state") == "ready");
    CHECK_THROWS_AS(rig.run("vocal.setPitchOffset", {{"clip", added.at("clip")}, {"points", {{{"tick", -1}}}}}),
                    app::AppError);
}

TEST_CASE("a phrase the singer cannot sing shows its error on the track and plays nothing") {
    VocalRig rig;
    rig.log->failure = "no oto entry for la";
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}});
    REQUIRE(processUntil([&] { return rig.status(added.at("track")).at("failed") == 1; }));
    const std::string id = added.at("track");
    CHECK(processUntil([&] {
        return rig.controller->trackErrors().value(QString::fromStdString(id)).toString().contains("no oto entry");
    }));
    CHECK(rig.status(added.at("track")).at("phrases")[0].at("error") == "no oto entry for la");
    CHECK(rig.engineTrack(added.at("track")).audioClips.empty());

    rig.log->failure.clear();
    rig.run("vocal.render", {{"track", added.at("track")}});
    CHECK(rig.status(added.at("track")).at("ready") == 1);
}

TEST_CASE("project.waitReady and exports wait for every phrase to render") {
    VocalRig rig;
    rig.log->hold = true;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}, {2, 62, "li"}});
    QTimer::singleShot(100, [&] { rig.log->release(); });
    rig.run("project.waitReady");
    CHECK(rig.status(added.at("track")).at("ready") == 2);

    rig.log->hold = true;
    rig.run("midi.transpose", {{"clip", added.at("clip")}, {"semitones", 1}});
    QTimer::singleShot(100, [&] { rig.log->release(); });
    rig.run("export.mix", {{"path", rig.path("mix.wav").string()}});
    CHECK(rig.status(added.at("track")).at("ready") == 2);
    CHECK(std::filesystem::exists(rig.path("mix.wav")));

    rig.controller->project().editTrack(model::TrackId{added.at("track").get<std::string>()}, "drop voice",
                                        [](model::Track& track) { track.data["voice"] = ""; });
    CHECK_THROWS_WITH(rig.run("export.mix", {{"path", rig.path("mix.wav").string()}}),
                      ContainsSubstring("Choose a voice"));
}

TEST_CASE("type lyrics spreads kanji by the voice's default language on a track with none") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, ""}, {1, 62, ""}});
    const Json written = rig.run("vocal.setLyrics", {{"clip", added.at("clip")}, {"text", "今日 は"}});
    CHECK(written.at("unused") == Json{"は"});

    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "zeta"}});
    const Json plain = rig.run("vocal.setLyrics", {{"clip", added.at("clip")}, {"text", "今日 は"}});
    CHECK(plain.at("unused").empty());
}

TEST_CASE("a lyric in brackets sings exactly the phonemes it spells") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "[hh ow  l d]"}, {2, 62, "hold"}});
    REQUIRE(processUntil([&] { return rig.log->callCount() == 2; }));
    const std::scoped_lock lock(rig.log->mutex);
    const auto spelled = std::ranges::find_if(
        rig.log->calls, [](const vocal::Phrase& phrase) { return phrase.notes.front().lyric == "[hh ow  l d]"; });
    const auto plain = std::ranges::find_if(
        rig.log->calls, [](const vocal::Phrase& phrase) { return phrase.notes.front().lyric == "hold"; });
    REQUIRE(spelled != rig.log->calls.end());
    REQUIRE(plain != rig.log->calls.end());
    CHECK(spelled->notes.front().phonemes == std::vector<std::string>{"hh", "ow", "l", "d"});
    CHECK(plain->notes.front().phonemes.empty());
}

TEST_CASE("vocal.phrases lists the words the singer guessed as notices, and a phrase with none lists none") {
    VocalRig rig;
    rig.log->notices = {"zorblax guessed from spelling"};
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "zorblax"}});
    REQUIRE(processUntil([&] { return rig.status(added.at("track")).at("ready") == 1; }));
    CHECK_FALSE(rig.status(added.at("track")).at("phrases")[0].contains("notices"));
    const Json phrases = rig.run("vocal.phrases", {{"track", added.at("track")}});
    CHECK(phrases.at("phrases")[0].at("notices") == Json::array({"zorblax guessed from spelling"}));

    rig.log->notices.clear();
    rig.addNotes(added.at("clip"), {{2, 60, "hold"}});
    REQUIRE(processUntil([&] { return rig.status(added.at("track")).at("ready") == 2; }));
    const Json later = rig.run("vocal.phrases", {{"track", added.at("track")}});
    CHECK_FALSE(later.at("phrases")[1].contains("notices"));
}

TEST_CASE("a vocal track sings as the speaker and with the expression set on its voice") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}});
    const Json set = rig.run("vocal.setVoice", {{"track", added.at("track")},
                                                {"voice", "teto"},
                                                {"speaker", "Nectar"},
                                                {"gender", 25},
                                                {"energy", -30}})
                         .at("tracks")
                         .at(0);
    CHECK(set.at("speaker") == "Nectar");
    CHECK(set.at("speakers") == Json::array({"Root", "Nectar"}));
    CHECK(set.at("expression") == Json{{"gender", 25.0}, {"energy", -30.0}});
    CHECK(set.at("expressionFields") == Json::array({"gender", "velocity", "energy"}));
    REQUIRE(processUntil([&] {
        const std::scoped_lock lock(rig.log->mutex);
        return std::ranges::any_of(rig.log->calls,
                                   [](const vocal::Phrase& phrase) { return phrase.speaker == "Nectar"; });
    }));
    {
        const std::scoped_lock lock(rig.log->mutex);
        const vocal::Phrase& sung = rig.log->calls.back();
        CHECK(sung.speaker == "Nectar");
        CHECK(sung.expression.gender == 25.0);
        CHECK(sung.expression.energy == -30.0);
        CHECK(sung.expression.velocity == 100.0);
    }
}

TEST_CASE("setting the voice names speakers and languages as the voice spells them, and refuses the others") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    const auto setVoice = [&](Json params) {
        params["track"] = added.at("track");
        params["voice"] = "teto";
        return rig.run("vocal.setVoice", params).at("tracks").at(0);
    };
    const Json set = setVoice({{"speaker", "nectar"}, {"language", "EN"}});
    CHECK(set.at("speaker") == "Nectar");
    CHECK(set.at("language") == "en");
    CHECK_THROWS_WITH(setVoice({{"speaker", "Zed"}}), ContainsSubstring("Root, Nectar"));
    CHECK_THROWS_WITH(setVoice({{"language", "xx"}}), ContainsSubstring("en, ja"));
    CHECK(rig.status(added.at("track")).at("speaker") == "Nectar");
}

TEST_CASE("setting another voice clears the speaker, and setting the same voice keeps it") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "teto"}, {"speaker", "Nectar"}});
    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "teto"}, {"gender", 25}});
    CHECK(rig.status(added.at("track")).at("speaker") == "Nectar");
    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "zeta"}});
    CHECK(rig.status(added.at("track")).at("speaker") == "");
}

TEST_CASE("setting an expression value out of its range, or one the voice does not take, is refused") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    const auto setVoice = [&](Json params) {
        params["track"] = added.at("track");
        params["voice"] = "teto";
        return rig.run("vocal.setVoice", params);
    };
    CHECK_THROWS_WITH(setVoice({{"gender", 500}}), ContainsSubstring("gender") && ContainsSubstring("-100 to 100"));
    CHECK_THROWS_WITH(setVoice({{"velocity", 201}}), ContainsSubstring("velocity"));
    CHECK_THROWS_WITH(setVoice({{"voicing", -1}}), ContainsSubstring("voicing"));
    CHECK_THROWS_WITH(setVoice({{"tension", 1}}),
                      ContainsSubstring("does not take tension") && ContainsSubstring("gender, velocity, energy"));
    CHECK(rig.track(added.at("track")).data.value("expression", Json::object()).empty());
}

TEST_CASE(
    "a speaker or expression change renders again, an unchanged project keeps its render, and a value the voice "
    "ignores changes nothing") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    rig.addNotes(added.at("clip"), {{0, 60, "la"}});
    const auto key = [&] { return rig.renders->status(rig.track(added.at("track"))).phrases.at(0).key; };
    const std::string original = key();
    CHECK(key() == original);

    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "teto"}, {"speaker", "Nectar"}});
    const std::string nectar = key();
    CHECK(nectar != original);
    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "teto"}, {"energy", -30}});
    const std::string quieter = key();
    CHECK(quieter != nectar);
    rig.run("vocal.setVoice", {{"track", added.at("track")}, {"voice", "teto"}, {"energy", 0}});
    CHECK(key() == nectar);

    rig.controller->project().editTrack(model::TrackId{added.at("track").get<std::string>()}, "ignored value",
                                        [](model::Track& track) { track.data["expression"] = {{"tension", 5.0}}; });
    CHECK(key() == nectar);
}

TEST_CASE("setting another voice drops the language and expression it lacks, unless the call sets a language") {
    VocalRig rig;
    const Json added = rig.run("vocal.add");
    const auto setVoice = [&](const std::string& voice, Json params) {
        params["track"] = added.at("track");
        params["voice"] = voice;
        return rig.run("vocal.setVoice", params).at("tracks").at(0);
    };
    setVoice("teto", {{"language", "ja"}, {"gender", 25}, {"energy", -30}, {"speaker", "Nectar"}});

    const Json plain = setVoice("zeta", Json::object());
    CHECK(plain.at("language") == "");
    CHECK(plain.at("speaker") == "");
    CHECK(plain.at("expression").empty());

    const Json rich = setVoice("teto", {{"language", "ja"}});
    CHECK(rich.at("language") == "ja");
    CHECK(rich.at("expression").empty());
}
