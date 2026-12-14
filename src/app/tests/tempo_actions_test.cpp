#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

std::vector<float> clickTrack(double bpm, double seconds) {
    std::vector<float> samples(static_cast<std::size_t>(seconds * kRate), 0.0F);
    for (double at = 0.25; at < seconds; at += 60.0 / bpm) {
        const auto start = static_cast<std::size_t>(at * kRate);
        for (std::size_t i = 0; i < 200 && start + i < samples.size(); ++i) {
            samples[start + i] =
                static_cast<float>(0.8 * std::exp(-static_cast<double>(i) / 30.0) * (i % 2 == 0 ? 1 : -1));
        }
    }
    return samples;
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
