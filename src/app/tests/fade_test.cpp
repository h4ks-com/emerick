#include <sndfile.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <string>
#include <vector>

#include "emerick/engine/sound_file.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;
using Catch::Approx;

namespace {

float sampleAt(const std::filesystem::path& path, core::Frames frame) {
    SF_INFO info{};
    SNDFILE* file = engine::openSoundFile(path, SFM_READ, &info);
    REQUIRE(file != nullptr);
    std::vector<float> samples(static_cast<std::size_t>(info.channels));
    sf_seek(file, frame, SEEK_SET);
    sf_readf_float(file, samples.data(), 1);
    sf_close(file);
    return samples.at(0);
}

std::string importOnes(ProjectRig& rig, const std::string& track, const std::string& at) {
    writeConstant(rig.path("ones.wav"), 48000, 1.0F);
    return rig.run("clip.import", {{"track", track}, {"path", rig.path("ones.wav").string()}, {"at", at}}).at("id");
}

}  // namespace

TEST_CASE("clip fades take shapes and curves, and a shape change on the selection undoes as one step") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio").at("id");
    const std::string first = importOnes(rig, track, "1.1.0");
    const std::string second = importOnes(rig, track, "3.1.0");

    const Json fade = rig.run("clip.setFade", {{"clip", first}, {"fadeInShape", "sCurve"}, {"fadeOutCurve", 3}});
    CHECK(fade.at("fadeInShape") == "sCurve");
    CHECK(fade.at("fadeOutCurve") == 1.0);
    CHECK_THROWS_AS(rig.run("clip.setFade", {{"clip", first}, {"fadeOutShape", "wobbly"}}), AppError);

    rig.run("selection.set", {{"clips", {first, second}}});
    const Json shaped = rig.run("clip.setFadeOutShape", {{"shape", "exponential"}});
    CHECK(shaped.at("clips").at(0).at("fadeOutShape") == "exponential");
    CHECK(shaped.at("clips").at(1).at("fadeOutShape") == "exponential");
    rig.controller->project().undo();
    const Json clips = projectState(*rig.controller).at("tracks").at(0).at("clips");
    CHECK(clips.at(0).at("fadeOutShape") == "linear");
    CHECK(clips.at(1).at("fadeOutShape") == "linear");
    CHECK(clips.at(0).at("fadeInShape") == "sCurve");
}

double rmsAround(const std::filesystem::path& stem, core::Frames center, core::Frames half) {
    double sum = 0.0;
    for (core::Frames frame = center - half; frame < center + half; ++frame) {
        const double sample = sampleAt(stem, frame);
        sum += sample * sample;
    }
    return std::sqrt(sum / static_cast<double>(2 * half));
}

std::string importAlternating(ProjectRig& rig, const std::string& track, const std::string& at) {
    std::vector<float> samples(48000);
    for (std::size_t frame = 0; frame < samples.size(); ++frame) {
        samples[frame] = frame % 2 == 0 ? 1.0F : -1.0F;
    }
    writeWav(rig.path("alternating.wav"), {samples}, kRate);
    return rig.run("clip.import", {{"track", track}, {"path", rig.path("alternating.wav").string()}, {"at", at}})
        .at("id");
}

TEST_CASE("create crossfade fades overlapping clips over the overlap, and export plays the shapes") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Pad"}}).at("id");
    const std::string first = importOnes(rig, track, "1.1.0");
    const std::string second = importAlternating(rig, track, "2.1.0");
    CHECK_THROWS_AS(rig.run("clip.crossfade", {{"clip", first}}), AppError);
    rig.run("clip.move", {{"clip", second}, {"start", 1440}});

    const Json faded = rig.run("clip.crossfade", {{"clip", second}});
    CHECK(faded.at("clips").at(0).at("fadeIn") == 480);
    CHECK(faded.at("clips").at(0).at("fadeInShape") == "equalPower");
    const Json clips = projectState(*rig.controller).at("tracks").at(0).at("clips");
    CHECK(clips.at(0).at("fadeOut") == 480);
    CHECK(clips.at(0).at("fadeOutShape") == "equalPower");

    rig.run("export.stems", {{"folder", rig.path("stems").string()}});
    const auto stem = rig.path("stems") / "Pad.wav";
    const auto frameAt = [&](core::Ticks ticks) {
        return rig.controller->project().document().tempo.ticksToFrames(ticks, kRate);
    };
    CHECK(sampleAt(stem, frameAt(720)) == 1.0F);
    CHECK(rmsAround(stem, frameAt(1440 + 240), 100) == Approx(1.0).margin(0.05));
}

TEST_CASE("a crossfade between clips holding the same audio fades linearly and keeps the level") {
    ProjectRig rig;
    const std::string track = rig.run("track.addAudio", {{"name", "Pad"}}).at("id");
    const std::string first = importOnes(rig, track, "1.1.0");
    const std::string second = importOnes(rig, track, "2.1.0");
    rig.run("clip.move", {{"clip", second}, {"start", 1440}});

    const Json faded = rig.run("clip.crossfade", {{"clip", second}});
    CHECK(faded.at("clips").at(0).at("fadeInShape") == "linear");
    CHECK(projectState(*rig.controller).at("tracks").at(0).at("clips").at(0).at("fadeOutShape") == "linear");

    rig.run("export.stems", {{"folder", rig.path("stems").string()}});
    const auto stem = rig.path("stems") / "Pad.wav";
    const core::Frames mid = rig.controller->project().document().tempo.ticksToFrames(1440 + 240, kRate);
    CHECK(sampleAt(stem, mid) == Approx(1.0F).margin(1e-3));
}
