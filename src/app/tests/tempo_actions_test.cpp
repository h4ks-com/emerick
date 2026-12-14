#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

std::vector<float> clickTrack(double bpm, double seconds, double rate = kRate) {
    std::vector<float> samples(static_cast<std::size_t>(seconds * rate), 0.0F);
    for (double at = 0.25; at < seconds; at += 60.0 / bpm) {
        const auto start = static_cast<std::size_t>(at * rate);
        for (std::size_t i = 0; i < 200 && start + i < samples.size(); ++i) {
            samples[start + i] =
                static_cast<float>(0.8 * std::exp(-static_cast<double>(i) / 30.0) * (i % 2 == 0 ? 1 : -1));
        }
    }
    return samples;
}

Json identityWarp(double seconds) {
    return Json::array(
        {Json{{"srcSec", 0.0}, {"tick", 0}}, Json{{"srcSec", seconds}, {"tick", static_cast<int>(seconds * 1920)}}});
}

std::string importClicks(ProjectRig& rig, const std::string& track, const std::string& name, const std::string& at,
                         double seconds) {
    writeWav(rig.path(name), {clickTrack(123, seconds)}, kRate);
    return rig.run("clip.import", {{"track", track}, {"path", rig.path(name).string()}, {"at", at}}).at("id");
}

const model::AudioClip& audioClipOf(const ProjectRig& rig, const std::string& clip) {
    return std::get<model::AudioClip>(*rig.controller->project().findClip(model::ClipId{clip})->clip);
}

bool listsHalf(const Json& result, double bpm) {
    for (const Json& candidate : result.at("candidates")) {
        if (candidate.at("relation") == "half" && std::abs(candidate.at("bpm").get<double>() - bpm) < 1) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("audio detectTempo reads a file, a clip and a track, and applies the tempo when asked") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Drums"}}).at("id");
    writeWav(rig.path("clicks.wav"), {clickTrack(123, 15)}, kRate);
    const std::string clip =
        rig.run("clip.import", {{"track", track}, {"path", rig.path("clicks.wav").string()}, {"at", "3.1.0"}}).at("id");

    const Json byFile = rig.run("audio.detectTempo", {{"path", rig.path("clicks.wav").string()}});
    const Json byClip = rig.run("audio.detectTempo", {{"clip", clip}});
    const Json byTrack = rig.run("audio.detectTempo", {{"track", track}, {"apply", true}});

    CHECK(std::abs(byFile.at("bpm").get<double>() - 123) < 1);
    CHECK(listsHalf(byFile, 61.5));
    CHECK(std::abs(byFile.at("firstBeatSec").get<double>() - 0.25) < 0.03);
    CHECK(byClip.at("bpm") == byFile.at("bpm"));
    CHECK(std::abs(byClip.at("firstBeatSec").get<double>() - 4.25) < 0.03);
    CHECK(byTrack.at("bpm") == byFile.at("bpm"));
    CHECK(rig.controller->project().document().tempo.bpm == byTrack.at("bpm").get<double>());
    CHECK_THROWS_AS(rig.run("audio.detectTempo"), AppError);
}

TEST_CASE("audio detectTempo labels its confidence and applies a tempo near a whole BPM as that whole BPM") {
    ProjectRig rig;
    writeWav(rig.path("near.wav"), {clickTrack(100.12, 20)}, kRate);
    writeWav(rig.path("between.wav"), {clickTrack(100.5, 20)}, kRate);

    const Json near = rig.run("audio.detectTempo", {{"path", rig.path("near.wav").string()}, {"apply", true}});
    CHECK(near.at("message").get<std::string>().starts_with(std::format(
        "{:.1f} BPM, confidence {:.2f}", near.at("bpm").get<double>(), near.at("confidence").get<double>())));
    CHECK(near.at("message").get<std::string>().ends_with(", project tempo set to 100 BPM"));
    CHECK(rig.controller->project().document().tempo.bpm == 100);

    const Json between = rig.run("audio.detectTempo", {{"path", rig.path("between.wav").string()}, {"apply", true}});
    CHECK(std::abs(between.at("bpm").get<double>() - 100.5) < 0.1);
    CHECK(rig.controller->project().document().tempo.bpm == between.at("bpm").get<double>());
}

TEST_CASE("midi detectTempo reads the tempo a part was played at") {
    ProjectRig rig;
    const std::string track = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    const std::string clip = rig.run("midi.addClip", {{"track", track}, {"at", 0}, {"length", 30720}}).at("id");
    for (int beat = 0; beat < 24; ++beat) {
        rig.run("midi.addNote", {{"clip", clip}, {"pitch", 60}, {"start", 1280 * beat}, {"length", 240}});
    }

    const Json byClip = rig.run("midi.detectTempo", {{"clip", clip}});
    const Json byTrack = rig.run("midi.detectTempo", {{"track", track}});

    CHECK(std::abs(byClip.at("bpm").get<double>() - 90) < 1);
    CHECK(std::abs(byClip.at("firstBeatSec").get<double>()) < 0.01);
    CHECK(byTrack.at("bpm") == byClip.at("bpm"));
}

TEST_CASE("midi detectTempo reads a part played up to 20 ms off the beat with a usable confidence") {
    constexpr std::array<int, 24> kOffsetTicks{0,  31, -27, 12, -38, 22, -9,  38, -18, 5,  -33, 27,
                                               -4, 15, -24, 36, -12, 9,  -36, 19, -2,  33, -30, 24};
    ProjectRig rig;
    const std::string track = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    const std::string clip = rig.run("midi.addClip", {{"track", track}, {"at", 0}, {"length", 32000}}).at("id");
    for (std::size_t beat = 0; beat < kOffsetTicks.size(); ++beat) {
        rig.run("midi.addNote", {{"clip", clip},
                                 {"pitch", 60},
                                 {"start", 100 + (1280 * static_cast<int>(beat)) + kOffsetTicks.at(beat)},
                                 {"length", 240}});
    }

    const Json result = rig.run("midi.detectTempo", {{"clip", clip}});

    CHECK(std::abs(result.at("bpm").get<double>() - 90) < 1);
    CHECK(result.at("confidence").get<double>() > 0.5);
    CHECK(std::abs(result.at("firstBeatSec").get<double>() - (100 * 0.5 / 960)) < 0.03);
}

TEST_CASE("audio detectTempo reads a warped clip at the tempo its warp plays") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Drums"}}).at("id");
    writeWav(rig.path("clicks.wav"), {clickTrack(100, 12)}, kRate);
    const std::string clip =
        rig.run("clip.import", {{"track", track}, {"path", rig.path("clicks.wav").string()}, {"at", 0}}).at("id");
    rig.run("clip.setStretchMode", {{"clip", clip}, {"mode", "poly"}});
    rig.run("clip.setWarpMarkers",
            {{"clip", clip},
             {"markers", Json::array({Json{{"srcSec", 0.0}, {"tick", 0}}, Json{{"srcSec", 12.0}, {"tick", 19200}}})}});

    const Json result = rig.run("audio.detectTempo", {{"clip", clip}});

    CHECK(std::abs(result.at("bpm").get<double>() - 120) < 1);
}

TEST_CASE("audio detectTempo waits only for the renders of the clips it reads") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Drums"}}).at("id");
    const std::string healthy = importClicks(rig, track, "healthy.wav", "1.1.0", 8);
    const std::string broken = importClicks(rig, track, "broken.wav", "5.1.0", 8);
    std::filesystem::remove(audioClipPath(audioClipOf(rig, broken), rig.controller->folder()));
    rig.run("clip.setStretchMode", {{"clip", broken}, {"mode", "poly"}});
    rig.run("clip.setWarpMarkers", {{"clip", broken}, {"markers", identityWarp(6)}});
    rig.run("clip.setMute", {{"clip", broken}, {"value", true}});

    CHECK(std::abs(rig.run("audio.detectTempo", {{"clip", healthy}}).at("bpm").get<double>() - 123) < 1);
    CHECK(std::abs(rig.run("audio.detectTempo", {{"track", track}}).at("bpm").get<double>() - 123) < 1);
}

TEST_CASE("audio detectTempo mixes clips at another rate than the project's with a warped one") {
    constexpr double kFileRate = 44100;
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Drums"}}).at("id");
    const std::string plain = importClicks(rig, track, "plain.wav", "1.1.0", 8);
    const std::string warped = importClicks(rig, track, "warped.wav", "5.1.0", 8);
    for (const std::string& clip : {plain, warped}) {
        writeWav(audioClipPath(audioClipOf(rig, clip), rig.controller->folder()), {clickTrack(123, 8, kFileRate)},
                 kFileRate);
    }
    rig.run("clip.setStretchMode", {{"clip", warped}, {"mode", "poly"}});
    rig.run("clip.setWarpMarkers", {{"clip", warped}, {"markers", identityWarp(6)}});

    const Json result = rig.run("audio.detectTempo", {{"track", track}});

    CHECK(std::abs(result.at("bpm").get<double>() - 123) < 1);
}
