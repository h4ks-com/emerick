#include <sndfile.h>

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <span>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/event_wait.hpp"
#include "emerick/app/instruments.hpp"
#include "emerick/app/plugin_actions.hpp"
#include "emerick/app/plugin_catalog.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/stem_export.hpp"
#include "emerick/app/track_analysis.hpp"
#include "emerick/engine/sound_file.hpp"
#include "emerick/model/json.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

const std::string kSine = "org.emerick.test.sine";

struct InstrumentRig : ProjectRig {
    InstrumentRig() {
        registerPluginActions(registry, nav, catalog);
        registerInstrumentActions(registry, *controller, nav, catalog, path("libraries"));
        registry.setSetting(kClapFoldersSetting, Json::array({EMERICK_TEST_CLAP_FOLDER}));
    }

    model::TrackId addSynth() {
        const Json added = run("track.addInstrument", {{"plugin", kSine}});
        return model::TrackId{added.at("id").get<std::string>()};
    }

    // The test folder holds a bundle that hangs, so a short timeout keeps each scan quick.
    PluginCatalog catalog{{.cacheFolder = path("cache"),
                           .scanner = EMERICK_PLUGIN_SCANNER,
                           .folders = {},
                           .timeout = std::chrono::milliseconds(500)}};
};

std::vector<std::uint8_t> levelState(float level) {
    const auto bytes = std::bit_cast<std::array<std::uint8_t, sizeof(float)>>(level);
    return {bytes.begin(), bytes.end()};
}

void addNote(ProjectController& controller, const model::TrackId& id) {
    controller.project().editTrack(id, "add note", [](model::Track& track) {
        model::MidiClip clip;
        clip.length = 960;
        clip.notes = {{.pitch = 69, .velocity = 100, .start = 0, .length = 480, .channel = 1}};
        track.clips.emplace_back(clip);
    });
    controller.flush();
}

float loudest(const std::vector<float>& samples) {
    return std::ranges::max(samples | std::views::transform([](float sample) { return std::abs(sample); }));
}

}  // namespace

TEST_CASE("track.addInstrument adds a MIDI track that plays its clips through the instrument into its audio output") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    const model::Track& track = *rig.controller->project().track(id);
    CHECK(track.kind == "midi");
    CHECK(track.name == "Test Sine");
    REQUIRE(track.instrument.has_value());
    CHECK(track.instrument->pluginId == kSine);
    addNote(*rig.controller, id);
    CHECK(rig.controller->trackErrors().value(QString::fromStdString(id.value)).toString().isEmpty());

    rig.controller->play();
    rig.audio->process(kBlock * 64);
    CHECK(loudest(rig.audio->output("interface", 1)) > 0.4F);
    CHECK(rig.run("send.add", {{"track", id.value}, {"bus", rig.run("track.addBus").at("id")}}).contains("sends"));
}

TEST_CASE("a MIDI track sends MIDI out until it loads an instrument, which plays it into the default audio output") {
    InstrumentRig rig;
    const model::TrackId id{rig.run("track.addMidi", {{"midiOut", {{"port", kMidiPort}}}}).at("id").get<std::string>()};
    CHECK(rig.controller->project().track(id)->audioOut.deviceId.empty());
    addNote(*rig.controller, id);
    try {
        rig.run("insert.add", {{"track", id.value}, {"type", "eq"}});
        FAIL("a MIDI track without an instrument took an insert");
    } catch (const AppError& error) {
        CHECK(std::string{error.what()}.ends_with("load an instrument on this MIDI track first"));
    }

    rig.controller->play();
    rig.audio->process(kBlock * 64);
    REQUIRE(processUntil([&] { return rig.controller->engine().midiFlushed(); }));
    CHECK(std::ranges::any_of(rig.midi->sent(kMidiPort), [](const engine::SentMidi& message) {
        return message.bytes.size() == 3 && message.bytes[0] == 0x90 && message.bytes[1] == 69;
    }));
    CHECK(loudest(rig.audio->output("interface", 1)) == 0.0F);
    rig.controller->stop();

    rig.run("instrument.load", {{"track", id.value}, {"plugin", kSine}});
    CHECK(rig.controller->project().track(id)->audioOut.deviceId == "interface");
    rig.controller->flush();
    rig.controller->locate(0);
    rig.controller->play();
    rig.audio->process(kBlock * 64);
    CHECK(loudest(rig.audio->output("interface", 1)) > 0.4F);
}

TEST_CASE("a piano roll key plays through the track's instrument until its note-off") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    rig.controller->engine().keepWarm(true);
    const Json key = {{"track", id.value}, {"pitch", 69}};
    const Json played = rig.run("midi.audition", key);
    CHECK(played.at("sent") == true);
    CHECK(played.at("instrument") == true);
    const auto held = static_cast<std::size_t>(rig.audio->processedFrames());
    rig.audio->process(kBlock * 16);
    rig.run("midi.audition", {{"track", id.value}, {"pitch", 69}, {"on", false}});
    const auto released = static_cast<std::size_t>(rig.audio->processedFrames());
    rig.audio->process(kBlock * 16);

    const std::vector<float> output = rig.audio->output("interface", 1);
    CHECK(loudest({output.begin() + static_cast<std::ptrdiff_t>(held),
                   output.begin() + static_cast<std::ptrdiff_t>(released)}) > 0.4F);
    CHECK(loudest({output.begin() + static_cast<std::ptrdiff_t>(released), output.end()}) == 0.0F);
}

TEST_CASE("instrument.remove clears the slot and the track plays no audio again") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    REQUIRE(rig.controller->instruments().find(id) != nullptr);
    const Json bus = rig.run("track.addBus").at("id");
    rig.run("instrument.remove", {{"track", id.value}});
    rig.controller->flush();
    CHECK_FALSE(rig.controller->project().track(id)->instrument.has_value());
    CHECK(rig.controller->instruments().find(id) == nullptr);
    try {
        rig.run("instrument.showEditor", {{"track", id.value}});
        FAIL("the editor of a removed instrument opened");
    } catch (const AppError& error) {
        CHECK(std::string{error.what()}.ends_with("load an instrument on this MIDI track first"));
    }
    CHECK_THROWS_AS(rig.run("send.add", {{"track", id.value}, {"bus", bus}}), AppError);
    rig.run("project.undo");
    CHECK(rig.controller->project().track(id)->instrument.has_value());
}

TEST_CASE("a project saves its instrument's current state and loads it back into the instrument") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    REQUIRE(rig.controller->instruments().find(id)->loadState(levelState(0.25F)));
    rig.controller->save();
    std::ifstream file(rig.controller->folder() / "project.json");
    const Json saved = Json::parse(file);
    CHECK(saved.at("format") == model::kFormatVersion);
    CHECK(saved.at("tracks")[0].at("instrument").at("state") == "AACAPg==");

    InstrumentRig other;
    other.controller->open(rig.controller->folder());
    other.controller->flush();
    const auto reopened = other.controller->instruments().find(id);
    REQUIRE(reopened != nullptr);
    CHECK(reopened->saveState() == levelState(0.25F));
}

TEST_CASE("a format 10 instrument track loads as a MIDI track with its instrument and state") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    REQUIRE(rig.controller->instruments().find(id)->loadState(levelState(0.25F)));
    rig.controller->save();
    const std::filesystem::path file = rig.controller->folder() / "project.json";
    Json saved = Json::parse(std::ifstream(file));
    saved.at("tracks")[0]["kind"] = "instrument";
    std::ofstream(file) << saved.dump();

    InstrumentRig other;
    other.controller->open(rig.controller->folder());
    other.controller->flush();
    const model::Track& track = *other.controller->project().track(id);
    CHECK(track.kind == "midi");
    REQUIRE(track.instrument.has_value());
    CHECK(track.instrument->pluginId == kSine);
    const auto reopened = other.controller->instruments().find(id);
    REQUIRE(reopened != nullptr);
    CHECK(reopened->saveState() == levelState(0.25F));
}

TEST_CASE("a missing instrument keeps its state and shows why the track is silent") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->project().editTrack(id, "move plugin", [](model::Track& track) {
        track.instrument->bundle = "/no/such/Synth.clap";
        track.instrument->state = levelState(0.75F);
    });
    rig.controller->flush();
    CHECK(rig.controller->instruments().find(id) == nullptr);
    const QString error = rig.controller->trackErrors().value(QString::fromStdString(id.value)).toString();
    CHECK(error.startsWith("Install Test Sine or load another instrument"));
    CHECK_THROWS_AS(rig.run("instrument.showEditor", {{"track", id.value}}), AppError);

    rig.controller->save();
    std::ifstream file(rig.controller->folder() / "project.json");
    CHECK(Json::parse(file).at("tracks")[0].at("instrument").at("state") == "AABAPw==");
}

TEST_CASE("showing the editor of an instrument without one says so") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    try {
        rig.run("instrument.showEditor", {{"track", id.value}});
        FAIL("the editor opened");
    } catch (const AppError& error) {
        CHECK(std::string{error.what()} == "Test Sine has no editor");
    }
    CHECK_THROWS_AS(rig.run("instrument.load", {{"track", rig.run("track.addAudio").at("id")}, {"plugin", kSine}}),
                    AppError);
}

TEST_CASE("a new General MIDI instrument plays the SoundFont the setting names, and keeps it in its state") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const std::filesystem::path soundFont = rig.path("Mine.sf2");
    std::ofstream{soundFont} << "sf2";
    rig.registry.setSetting(kGeneralMidiSoundFontSetting, soundFont.string());
    const Json added = rig.run("track.addInstrument", {{"plugin", kGeneralMidiPluginId}});
    const model::Track& track = *rig.controller->project().track(model::TrackId{added.at("id").get<std::string>()});
    REQUIRE(track.instrument.has_value());
    CHECK(track.name == "General MIDI");
    const std::string state(track.instrument->state.begin(), track.instrument->state.end());
    CHECK(std::filesystem::equivalent(state, soundFont));
}

TEST_CASE("instrument.params lists the instrument's params with their values") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    const Json listed = rig.run("instrument.params", {{"track", id.value}});
    CHECK(listed.at("editor") == false);
    REQUIRE(listed.at("params").size() == 1);
    const Json& level = listed.at("params")[0];
    CHECK(level.at("name") == "Level");
    CHECK(level.at("value") == 0.5);
    CHECK(level.at("text") == "50%");
    CHECK(level.at("stepped") == false);
    CHECK(rig.controller->instrumentsInfo().contains(QString::fromStdString(id.value)));
}

TEST_CASE("a script reads and sets the params of an instrument it just added, with no event loop turn between") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    CHECK(rig.run("instrument.params", {{"track", id.value}}).at("params").size() == 1);
    const model::TrackId other = rig.addSynth();
    rig.run("instrument.setParam", {{"track", other.value}, {"param", 0}, {"value", 0.25}});
    CHECK(rig.controller->project().track(other)->instrument->state == levelState(0.25F));
}

TEST_CASE("instrument.setParam sets the value as one undo step and the project keeps it") {
    InstrumentRig rig;
    const model::TrackId id = rig.addSynth();
    rig.controller->flush();
    rig.run("instrument.setParam", {{"track", id.value}, {"param", 0}, {"value", 0.25}});
    CHECK(rig.controller->project().track(id)->instrument->state == levelState(0.25F));
    CHECK(rig.controller->instruments().find(id)->paramValue(0) == 0.25);
    rig.controller->flush();
    CHECK(rig.controller->instruments().find(id)->paramValue(0) == 0.25);

    rig.run("project.undo");
    rig.controller->flush();
    CHECK(rig.controller->instruments().find(id)->paramValue(0) == 0.5);
    rig.run("project.redo");
    rig.controller->flush();
    CHECK(rig.controller->instruments().find(id)->paramValue(0) == 0.25);

    CHECK_THROWS_AS(rig.run("instrument.setParam", {{"track", id.value}, {"param", 0}, {"value", 2.0}}), AppError);
    CHECK_THROWS_AS(rig.run("instrument.setParam", {{"track", id.value}, {"param", 9}, {"value", 0.0}}), AppError);
    CHECK(rig.controller->instruments().find(id)->paramValue(0) == 0.25);

    rig.controller->save();
    InstrumentRig other;
    other.controller->open(rig.controller->folder());
    other.controller->flush();
    REQUIRE(other.controller->instruments().find(id) != nullptr);
    CHECK(other.controller->instruments().find(id)->paramValue(0) == 0.25);
}

TEST_CASE("picking a General MIDI sound shows its name and undoes to the piano") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const model::TrackId id{
        rig.run("track.addInstrument", {{"plugin", kGeneralMidiPluginId}}).at("id").get<std::string>()};
    rig.controller->flush();
    const auto sound = [&] { return rig.run("instrument.params", {{"track", id.value}}).at("params")[0]; };
    CHECK(sound().at("text") == "Acoustic Grand Piano");
    CHECK(sound().at("choices").size() == 128);
    rig.run("instrument.setParam", {{"track", id.value}, {"param", 0}, {"value", 40}});
    rig.controller->flush();
    CHECK(sound().at("text") == "Violin");
    rig.run("project.undo");
    rig.controller->flush();
    CHECK(sound().at("text") == "Acoustic Grand Piano");
}

TEST_CASE("instrument.setParam picks a stepped param's choice by its text and names a text no choice has") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const model::TrackId id{
        rig.run("track.addInstrument", {{"plugin", kGeneralMidiPluginId}}).at("id").get<std::string>()};
    rig.controller->flush();
    const Json set = rig.run("instrument.setParam", {{"track", id.value}, {"param", 0}, {"value", "Clavi"}});
    CHECK(set.at("text") == "Clavi");
    CHECK(set.at("value") == 7.0);
    CHECK(rig.run("instrument.setParam", {{"track", id.value}, {"param", 0}, {"value", "violin"}}).at("text") ==
          "Violin");

    const auto state = rig.controller->project().track(id)->instrument->state;
    try {
        rig.run("instrument.setParam", {{"track", id.value}, {"param", 0}, {"value", "clavx"}});
        FAIL("a text no choice has must throw");
    } catch (const AppError& error) {
        const std::string message = error.what();
        CHECK(message.contains("\"clavx\""));
        CHECK_FALSE(message.contains("Violin"));
    }
    CHECK(rig.controller->project().track(id)->instrument->state == state);
}

TEST_CASE("a choice text picks the exact match first, else the only case-insensitive match") {
    const engine::PluginParam voice{
        .id = 0,
        .name = "Voice",
        .choices = {"Colors Of Iberia Genos / Italian TenorSax", "Colors of Iberia Genos / Italian TenorSax",
                    "Colors of Iberia 2 Genos / Italian TenorSax", "Pop Genos / Clean Guitar"}};
    CHECK(paramChoice(voice, "Colors of Iberia Genos / Italian TenorSax") == 1);
    CHECK(paramChoice(voice, "pop genos / clean guitar") == 3);
}

TEST_CASE("an ambiguous or unknown choice text names up to three close choices") {
    const engine::PluginParam voice{
        .id = 0,
        .name = "Voice",
        .choices = {"Colors Of Iberia Genos / Italian TenorSax", "Colors of Iberia Genos / Italian TenorSax",
                    "Colors of Iberia 2 Genos / Italian TenorSax", "Pop Genos / Clean Guitar",
                    "Iberia Genos / Tenor Sax"}};
    const auto message = [&](const std::string& text) {
        try {
            (void)paramChoice(voice, text);
        } catch (const AppError& error) {
            return std::string{error.what()};
        }
        FAIL("the text must not pick a choice");
        return std::string{};
    };
    const std::string ambiguous = message("colors of iberia genos / italian tenorsax");
    CHECK(ambiguous.contains("did you mean"));
    CHECK(ambiguous.contains("\"Colors Of Iberia Genos / Italian TenorSax\""));
    CHECK(ambiguous.contains("\"Colors of Iberia Genos / Italian TenorSax\""));
    CHECK_FALSE(ambiguous.contains("Clean Guitar"));

    const std::string unknown = message("iberia tenorsax");
    CHECK(unknown.contains("did you mean"));
    CHECK(std::ranges::count(unknown, '/') == 3);
    CHECK_FALSE(unknown.contains("Clean Guitar"));
    CHECK(message("trumpet") == "Voice has no choice \"trumpet\", run instrument.params for its choices");
}

TEST_CASE("sampler.load plays an SFZ file through Emerick Sampler as one undo step") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const std::filesystem::path sine = std::filesystem::path{EMERICK_SAMPLER_SINE} / "sine.sfz";
    const model::TrackId id{rig.run("track.addMidi").at("id").get<std::string>()};
    CHECK(rig.run("sampler.load", {{"track", id.value}, {"path", sine.string()}}).at("message") == "Loaded sine");
    const model::Track& track = *rig.controller->project().track(id);
    REQUIRE(track.instrument.has_value());
    CHECK(track.instrument->pluginId == kSamplerPluginId);
    CHECK(Json::parse(track.instrument->state).at("path") == sine.string());
    rig.run("project.waitReady", {{"timeout", 10}});
    addNote(*rig.controller, id);
    rig.controller->play();
    rig.audio->process(kBlock * 64);
    CHECK(loudest(rig.audio->output("interface", 1)) > 0.05F);
    CHECK_THROWS_AS(rig.run("sampler.load", {{"track", id.value}, {"path", rig.path("none.sfz").string()}}), AppError);
    rig.run("project.undo");
    REQUIRE(rig.controller->project().track(id)->clips.empty());
    rig.run("project.undo");
    CHECK_FALSE(rig.controller->project().track(id)->instrument.has_value());
}

TEST_CASE("an export right after sampler.load waits for the SFZ file and plays it") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const model::TrackId id{rig.run("track.addMidi").at("id").get<std::string>()};
    rig.run("sampler.load",
            {{"track", id.value}, {"path", (std::filesystem::path{EMERICK_SAMPLER_SINE} / "sine.sfz").string()}});
    addNote(*rig.controller, id);
    const std::filesystem::path mix = rig.path("mix.wav");
    rig.run("export.mix", {{"path", mix.string()}});
    SF_INFO info{};
    SNDFILE* file = engine::openSoundFile(mix, SFM_READ, &info);
    REQUIRE(file != nullptr);
    std::vector<float> samples(static_cast<std::size_t>(info.frames * info.channels));
    sf_readf_float(file, samples.data(), info.frames);
    sf_close(file);
    CHECK(loudest(samples) > 0.05F);
}

TEST_CASE("analyzing again renders again once a sample beside a sampler's SFZ file changes") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const std::filesystem::path folder = rig.path("sine");
    std::filesystem::copy(EMERICK_SAMPLER_SINE, folder, std::filesystem::copy_options::recursive);
    const model::TrackId id{rig.run("track.addMidi").at("id").get<std::string>()};
    rig.run("sampler.load", {{"track", id.value}, {"path", (folder / "sine.sfz").string()}});
    addNote(*rig.controller, id);
    const auto lufs = [&] { return rig.run("tracks.analyze").at("tracks")[0].at("integratedLufs").get<double>(); };
    const double loud = lufs();

    AudioData sample = readAudio(folder / "sine.wav");
    for (std::vector<float>& channel : sample.channels) {
        std::ranges::transform(channel, channel.begin(), [](float value) { return value / 10; });
    }
    const auto written = std::filesystem::last_write_time(folder / "sine.wav");
    writeWav(folder / "sine.wav", sample.channels, sample.sampleRate);
    std::filesystem::last_write_time(folder / "sine.wav", written + std::chrono::seconds{1});
    CHECK(lufs() < loud - 10);
}

TEST_CASE("rendering each track and bus on its own core hands over exactly the chunks one render does") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting,
                            Json::array({EMERICK_TEST_CLAP_FOLDER, bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const model::TrackId synth = rig.addSynth();
    addNote(*rig.controller, synth);
    const model::TrackId piano{
        rig.run("track.addInstrument", {{"plugin", kGeneralMidiPluginId}}).at("id").get<std::string>()};
    addNote(*rig.controller, piano);
    rig.run("project.waitReady", {{"timeout", 10}});
    const model::TrackId second = rig.addSynth();
    addNote(*rig.controller, second);
    const std::string vox = rig.run("track.addAudio", {{"name", "Vox"}}).at("id");
    std::vector<float> wave(static_cast<std::size_t>(2 * kRate));
    for (std::size_t frame = 0; frame < wave.size(); ++frame) {
        wave[frame] = static_cast<float>(0.4 * std::sin(0.031 * static_cast<double>(frame)) *
                                         std::sin(0.0002 * static_cast<double>(frame)));
    }
    writeWav(rig.path("vox.wav"), {wave}, kRate);
    rig.run("clip.import", {{"track", vox}, {"path", rig.path("vox.wav").string()}, {"at", "1.2.0"}});
    const std::string verb = rig.run("track.addBus", {{"name", "Verb"}}).at("id");
    const std::string group = rig.run("track.addBus", {{"name", "Group"}}).at("id");
    rig.run("insert.add", {{"track", verb}, {"type", "reverb"}});
    rig.run("insert.add", {{"track", group}, {"type", "compressor"}});
    const std::string limiter = rig.run("insert.add", {{"track", vox}, {"type", "limiter"}}).at("id");
    rig.run("send.add", {{"track", vox}, {"bus", verb}, {"db", -6.0}});
    rig.run("send.add", {{"track", synth.value}, {"bus", verb}, {"db", -3.0}, {"pre", true}});
    rig.run("send.add", {{"track", piano.value}, {"bus", verb}, {"db", -6.0}});
    rig.run("track.setOutputBus", {{"track", second.value}, {"bus", group}});
    rig.run("track.setOutputBus", {{"track", verb}, {"bus", group}});
    rig.run("track.setPan", {{"track", second.value}, {"value", -0.4}});
    rig.run("automation.addPoint", {{"track", vox}, {"tick", 0}, {"value", -6.0}});
    rig.run("automation.addPoint", {{"track", vox}, {"tick", 1920}, {"value", 0.0}});
    rig.run("automation.addPoint", {{"track", group}, {"param", "pan"}, {"tick", 960}, {"value", 0.5}});
    rig.run("automation.addPoint", {{"track", vox}, {"param", limiter + ".ceiling"}, {"tick", 0}, {"value", -3.0}});
    rig.run("track.addMidi", {{"name", "Score"}});

    const model::Document document = liveDocument(*rig.controller, audibleTracks(rig.controller->project().document()));
    const engine::Session session = toSession(document, rig.registry, rig.controller->folder());
    const PlaybackContext context = playbackContext(*rig.controller, document);
    const std::vector<std::string> ids = analyzableTracks(rig.registry, document) |
                                         std::views::transform(&model::TrackId::value) | std::ranges::to<std::vector>();
    const auto frames = static_cast<engine::Frames>(3 * kRate);
    const auto collect = [](std::vector<std::vector<float>>& into) {
        return [&into](std::vector<std::vector<float>> chunk) {
            into.resize(chunk.size());
            for (std::size_t channel = 0; channel < chunk.size(); ++channel) {
                into[channel].insert(into[channel].end(), chunk[channel].begin(), chunk[channel].end());
            }
        };
    };
    std::vector<std::vector<float>> alone;
    const auto render = mixAndTracksRender(session, rig.registry, context, ids, kRate);
    render->process(frames, collect(alone), [&render] { render->idleInstruments(); });
    std::vector<std::vector<float>> across;
    renderMixAndTracks(session, rig.registry, context, ids, kRate, frames, collect(across));

    REQUIRE(across.size() == alone.size());
    CHECK(std::ranges::max(alone.front()) > 0.05F);
    for (std::size_t channel = 0; channel < alone.size(); ++channel) {
        INFO(channel);
        CHECK(across[channel] == alone[channel]);
    }
}

TEST_CASE(
    "an export after a mixer change plays the kept stems, and one after an instrument change renders them again") {
    InstrumentRig rig;
    const model::TrackId synth = rig.addSynth();
    addNote(*rig.controller, synth);
    const model::TrackId second = rig.addSynth();
    addNote(*rig.controller, second);
    const std::string verb = rig.run("track.addBus", {{"name", "Verb"}}).at("id");
    rig.run("insert.add", {{"track", verb}, {"type", "reverb"}});
    rig.run("send.add", {{"track", synth.value}, {"bus", verb}, {"db", -6.0}});
    rig.run("track.setOutputBus", {{"track", second.value}, {"bus", verb}});
    rig.run("insert.add", {{"track", second.value}, {"type", "limiter"}});
    const auto exportsAsOneRender = [&](const std::string& name) {
        const std::filesystem::path shared = rig.path(name + "-shared.wav");
        const std::filesystem::path own = rig.path(name + "-own.wav");
        rig.run("export.mix", {{"path", shared.string()}});
        const model::Document document =
            liveDocument(*rig.controller, audibleTracks(rig.controller->project().document()));
        exportMix(toSession(document, rig.registry, rig.controller->folder()), rig.registry,
                  playbackContext(*rig.controller, document), own, kRate);
        CHECK(readAudio(shared).channels == readAudio(own).channels);
    };
    rig.run("mix.inspect");
    rig.run("track.setGain", {{"track", synth.value}, {"db", -4.0}});
    rig.run("track.setPan", {{"track", second.value}, {"value", 0.3}});
    rig.run("automation.addPoint",
            {{"track", synth.value}, {"param", "send." + verb + ".level"}, {"tick", 480}, {"value", -2.0}});
    exportsAsOneRender("mixer");
    rig.run("instrument.setParam", {{"track", synth.value}, {"param", 0}, {"value", 0.25}});
    exportsAsOneRender("instrument");
}

TEST_CASE("sampler.load plays a file of an installed sound library") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const model::TrackId id{rig.run("track.addMidi").at("id").get<std::string>()};
    const auto load = [&](const Json& params) {
        Json all = params;
        all["track"] = id.value;
        return rig.run("sampler.load", all);
    };
    CHECK_THROWS_WITH(load({{"library", "vsco2-ce"}}), Catch::Matchers::ContainsSubstring("library.install"));
    const std::filesystem::path library = rig.path("libraries") / "vsco2-ce";
    std::filesystem::create_directories(library / "Strings");
    std::filesystem::copy(EMERICK_SAMPLER_SINE, library / "Strings", std::filesystem::copy_options::recursive);
    CHECK_THROWS_WITH(load({{"library", "vsco2-ce"}}), Catch::Matchers::ContainsSubstring("Strings/sine.sfz"));
    CHECK_THROWS_WITH(load({{"library", "vsco2-ce"}, {"file", "../../escape.sfz"}}),
                      Catch::Matchers::ContainsSubstring("outside"));
    CHECK(load({{"library", "vsco2-ce"}, {"file", "Strings/sine.sfz"}}).at("message") == "Loaded sine");
    CHECK(Json::parse(rig.controller->project().track(id)->instrument->state).at("path") ==
          std::filesystem::canonical(library / "Strings" / "sine.sfz").string());
}

TEST_CASE("a sampler whose SFZ file is gone warns on its track") {
    InstrumentRig rig;
    rig.registry.setSetting(kClapFoldersSetting, Json::array({bundledClapFolder(EMERICK_GM_APP_FOLDER).string()}));
    const model::TrackId id{rig.run("track.addMidi").at("id").get<std::string>()};
    rig.run("sampler.load",
            {{"track", id.value}, {"path", (std::filesystem::path{EMERICK_SAMPLER_SINE} / "sine.sfz").string()}});
    const std::string gone = Json{{"path", rig.path("gone.sfz").string()}}.dump();
    rig.controller->project().editTrack(
        id, "move file", [&](model::Track& track) { track.instrument->state.assign(gone.begin(), gone.end()); });
    rig.run("project.waitReady", {{"timeout", 10}});
    const auto warning = [&] {
        return rig.controller->trackErrors().value(QString::fromStdString(id.value)).toString();
    };
    CHECK(processEventsUntil([&] { return warning().contains("gone.sfz"); }, std::chrono::seconds(10)));
}
