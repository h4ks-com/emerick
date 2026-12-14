#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/event_wait.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/app/warp_plan.hpp"
#include "project_rig.hpp"

using Catch::Approx;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

// At the default 120 bpm a quarter note lasts half a second and a sixteenth 240 ticks.
constexpr double kSecondsPerTick = 0.5 / 960.0;
constexpr emerick::core::Ticks kSixteenth = 240;
constexpr std::chrono::milliseconds kRenderWait{30000};

// Decaying 440 Hz plucks starting at each of the seconds.
std::vector<float> plucks(const std::vector<double>& starts, double seconds) {
    std::vector<float> samples(static_cast<std::size_t>(seconds * kRate), 0.0F);
    for (const double start : starts) {
        const auto first = static_cast<std::size_t>(start * kRate);
        for (std::size_t frame = first; frame < samples.size(); ++frame) {
            const double t = static_cast<double>(frame - first) / kRate;
            samples[frame] +=
                static_cast<float>(0.5 * std::exp(-t * 12.0) * std::sin(2 * std::numbers::pi * 440.0 * t));
        }
    }
    return samples;
}

Json markers(double firstSec, emerick::core::Ticks firstTick, double secondSec, emerick::core::Ticks secondTick) {
    return Json::array(
        {Json{{"srcSec", firstSec}, {"tick", firstTick}}, Json{{"srcSec", secondSec}, {"tick", secondTick}}});
}

struct WarpRig {
    ProjectRig rig;
    std::string track;
    std::string clip;

    explicit WarpRig(const std::vector<double>& starts, double seconds = 3.0) {
        track = rig.run("track.addAudio", {{"name", "Guitar"}}).at("id");
        writeWav(rig.path("take.wav"), {plucks(starts, seconds)}, kRate);
        clip = rig.run("clip.import", {{"track", track}, {"path", rig.path("take.wav").string()}, {"at", 0}}).at("id");
    }

    [[nodiscard]] Json clipState() const { return clipResult(*rig.controller, emerick::model::ClipId{clip}); }
    [[nodiscard]] std::filesystem::path playedFile() const {
        const auto& tracks = rig.controller->engineTracks().tracks;
        const auto found = tracks.find(track);
        return found == tracks.end() ? std::filesystem::path{} : found->second.converted.audioClips.front().path;
    }
    [[nodiscard]] bool playsRender() const { return playedFile().parent_path().filename() == "warp"; }
    [[nodiscard]] const emerick::model::AudioClip& audioClip() const {
        return std::get<emerick::model::AudioClip>(
            *rig.controller->project().findClip(emerick::model::ClipId{clip})->clip);
    }
};

}  // namespace

TEST_CASE("audio onsets lists each note with a stable id, its tick and its offset from the grid") {
    // Late by 20 ms, early by 10 ms and on the grid, on sixteenths at 0.5, 1.0 and 1.5 seconds.
    WarpRig warp({0.52, 0.99, 1.5});
    const Json found = warp.rig.run("audio.onsets", {{"clip", warp.clip}, {"grid", kSixteenth}});
    const Json& onsets = found.at("onsets");
    REQUIRE(onsets.size() == 3);
    CHECK(onsets.at(0).at("offsetMs").get<double>() == Approx(20).margin(3));
    CHECK(onsets.at(1).at("offsetMs").get<double>() == Approx(-10).margin(3));
    CHECK(onsets.at(2).at("offsetMs").get<double>() == Approx(0).margin(3));
    CHECK(onsets.at(0).at("tick").get<double>() * kSecondsPerTick == Approx(0.52).margin(0.003));
    CHECK(onsets.at(0).at("note") == "A4");
    CHECK(found.at("summary").at("maxAbsMs").get<double>() == Approx(20).margin(3));
    CHECK(found.at("recommendedMode") == "mono");
    CHECK(warp.rig.run("audio.onsets", {{"clip", warp.clip}, {"grid", kSixteenth}}).at("onsets").at(1).at("id") ==
          onsets.at(1).at("id"));
}

TEST_CASE("the warp view's onsets return at once and arrive once a thread of their own analyzes the file") {
    WarpRig warp({0.52, 0.99, 1.5});
    const QString clip = QString::fromStdString(warp.clip);
    const int revision = warp.rig.controller->onsetsRevision();
    CHECK(warp.rig.controller->clipOnsets(clip, {}).isEmpty());
    CHECK(processUntil([&] { return warp.rig.controller->onsetsRevision() > revision; }));
    CHECK(warp.rig.controller->clipOnsets(clip, {}).size() == 3);
}

TEST_CASE("audio quantize moves the onsets toward the grid as one undo step and dry run changes nothing") {
    WarpRig warp({0.52, 0.99, 1.5});
    const Json plan = warp.rig.run("audio.quantize",
                                   {{"clip", warp.clip}, {"grid", kSixteenth}, {"strength", 1.0}, {"dryRun", true}});
    CHECK_FALSE(plan.at("applied").get<bool>());
    CHECK(plan.at("moves").size() == 2);
    CHECK_FALSE(warp.clipState().contains("warpMarkers"));

    const Json applied = warp.rig.run("audio.quantize", {{"clip", warp.clip}, {"grid", kSixteenth}, {"strength", 1.0}});
    CHECK(applied.at("applied").get<bool>());
    CHECK(applied.at("moves").at(0).at("shiftMs").get<double>() == Approx(-20).margin(3));
    const Json markers = warp.clipState().at("warpMarkers");
    REQUIRE(markers.size() == 3);
    CHECK(markers.at(0).at("tick") == 960);
    CHECK(markers.at(1).at("tick") == 1920);
    CHECK(warp.rig.run("audio.onsets", {{"clip", warp.clip}, {"grid", kSixteenth}})
              .at("summary")
              .at("maxAbsMs")
              .get<double>() < 1.5);

    warp.rig.run("project.undo");
    CHECK_FALSE(warp.clipState().contains("warpMarkers"));
}

TEST_CASE("audio quantize leaves onsets outside the window where they play and warns about a hard stretch") {
    WarpRig warp({0.52, 0.99, 1.5});
    const Json plan = warp.rig.run(
        "audio.quantize",
        {{"clip", warp.clip}, {"grid", kSixteenth}, {"strength", 1.0}, {"windowMs", 15}, {"dryRun", true}});
    CHECK(plan.at("moves").size() == 1);

    WarpRig squeezed({0.5, 0.6, 1.0});
    const Json hard = squeezed.rig.run("audio.quantize",
                                       {{"clip", squeezed.clip}, {"grid", 960}, {"strength", 1.0}, {"dryRun", true}});
    CHECK_FALSE(hard.at("warnings").empty());
}

TEST_CASE("clip set warp markers, stretch mode and clear warp each make one undo step") {
    WarpRig warp({0.5, 1.0});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 960, 1.0, 2400)}});
    CHECK(warp.clipState().at("warpMarkers").at(1).at("tick") == 2400);
    CHECK_THROWS_WITH(
        warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 2400, 1.0, 960)}}),
        Catch::Matchers::ContainsSubstring("later ticks"));

    warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "slice"}});
    CHECK(warp.clipState().at("stretchMode") == "slice");
    CHECK_THROWS(warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "granular"}}));
    warp.rig.run("clip.setStretchMode", {{"track", warp.track}, {"mode", "mono"}});
    CHECK(warp.clipState().at("stretchMode") == "mono");
    CHECK(warp.rig.registry.currentChoice("clip.setStretchMode", {{"track", QString::fromStdString(warp.track)}}) ==
          "mono");
    const std::string imported =
        warp.rig.run("clip.import", {{"track", warp.track}, {"path", warp.rig.path("take.wav").string()}, {"at", 7680}})
            .at("id");
    CHECK(clipResult(*warp.rig.controller, emerick::model::ClipId{imported}).at("stretchMode") == "mono");
    warp.rig.run("clip.setStretchMode", {{"clip", imported}, {"mode", "poly"}});
    CHECK(warp.clipState().at("stretchMode") == "mono");

    warp.rig.run("clip.clearWarp", {{"clip", warp.clip}});
    CHECK_FALSE(warp.clipState().contains("warpMarkers"));
    warp.rig.run("project.undo");
    CHECK(warp.clipState().contains("warpMarkers"));
}

TEST_CASE("audio align to warps a take onto the onsets of the reference take") {
    WarpRig warp({0.5, 1.0, 1.5});
    writeWav(warp.rig.path("double.wav"), {plucks({0.53, 0.98, 1.52}, 3.0)}, kRate);
    const std::string second = warp.rig.run("track.addAudio", {{"name", "Double"}}).at("id");
    const std::string take =
        warp.rig.run("clip.import", {{"track", second}, {"path", warp.rig.path("double.wav").string()}, {"at", 0}})
            .at("id");
    const Json aligned = warp.rig.run("audio.alignTo", {{"clip", take}, {"reference", warp.clip}});
    CHECK(aligned.at("moves").size() == 3);
    CHECK(aligned.at("warpMarkers").at(0).at("tick").get<double>() * kSecondsPerTick == Approx(0.5).margin(0.003));
}

TEST_CASE("a warped clip renders with its markers landing on time, plays the render and exports it") {
    WarpRig warp({0.52, 0.99, 1.5});
    warp.rig.run("audio.quantize", {{"clip", warp.clip}, {"grid", kSixteenth}, {"strength", 1.0}});
    const Json compared = warp.rig.run("audio.compare", {{"clip", warp.clip}, {"grid", kSixteenth}});
    CHECK(compared.at("timingErrorBeforeMs").get<double>() > 8.0);
    CHECK(compared.at("timingErrorAfterMs").get<double>() < 2.0);
    CHECK(std::abs(compared.at("pitchDriftCents").get<double>()) < 5.0);
    CHECK(std::abs(compared.at("levelChangeDb").get<double>()) < 1.0);

    const std::filesystem::path mix = warp.rig.path("mix.wav");
    warp.rig.run("export.mix", {{"path", mix.string()}, {"end", "3.1.0"}});
    const AudioData exported = readAudio(mix);
    const auto at = [&](double seconds) {
        return std::abs(exported.channels.front()[static_cast<std::size_t>(seconds * kRate)]);
    };
    // The first note moved from 0.52 to 0.5 seconds, so it sounds at 0.505 and the gap before 0.52 holds sound.
    CHECK(at(0.505) > 0.05F);
}

TEST_CASE("a stem of a muted track waits for its warp render") {
    WarpRig warp({0.52, 0.99, 1.5});
    warp.rig.run("track.setMute", {{"track", warp.track}, {"value", true}});
    warp.rig.run("audio.quantize", {{"clip", warp.clip}, {"grid", kSixteenth}, {"strength", 1.0}});
    warp.rig.run("export.stems", {{"folder", warp.rig.path("stems").string()}, {"tracks", {"Guitar"}}});
    const AudioData stem = readAudio(warp.rig.path("stems") / "Guitar.wav");
    CHECK(std::abs(stem.channels.front()[static_cast<std::size_t>(0.505 * kRate)]) > 0.05F);
}

TEST_CASE("a failed warp render fails the export naming the clip, shows on its track and renders again after an edit") {
    WarpRig warp({0.52, 0.99, 1.5});
    const std::filesystem::path file = audioClipPath(warp.audioClip(), warp.rig.controller->folder());
    std::ofstream(file, std::ios::trunc) << "not audio";
    warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "poly"}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    const std::filesystem::path mix = warp.rig.path("mix.wav");
    CHECK_THROWS_WITH(warp.rig.run("export.mix", {{"path", mix.string()}}),
                      Catch::Matchers::ContainsSubstring("cannot warp clip"));
    const Json state = projectState(*warp.rig.controller);
    REQUIRE(state.at("warpErrors").size() == 1);
    CHECK(state.at("warpErrors").at(0).at("track") == warp.track);
    CHECK(processEventsUntil(
        [&] {
            return warp.rig.controller->trackErrors()
                .value(QString::fromStdString(warp.track))
                .toString()
                .contains("cannot warp clip");
        },
        kRenderWait));

    writeWav(file, {plucks({0.52, 0.99, 1.5}, 3.0)}, kRate);
    warp.rig.run("track.rename", {{"track", warp.track}, {"name", "Lead"}});
    warp.rig.run("export.mix", {{"path", mix.string()}});
    CHECK_FALSE(projectState(*warp.rig.controller).contains("warpErrors"));
}

TEST_CASE("a warp render the cache cannot hold fails once and stays failed until the clip changes") {
    WarpRig warp({0.52, 0.99, 1.5});
    const std::filesystem::path cache = warp.rig.controller->folder() / "cache" / "warp";
    std::filesystem::create_directories(cache);
    std::filesystem::permissions(cache, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "poly"}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    CHECK_THROWS_WITH(warp.rig.run("export.mix", {{"path", warp.rig.path("mix.wav").string()}}),
                      Catch::Matchers::ContainsSubstring("cannot write"));
    int rendered = 0;
    int failed = 0;
    QObject::connect(&warp.rig.controller->warpRenders(), &WarpRenders::rendered, [&] { ++rendered; });
    QObject::connect(&warp.rig.controller->warpRenders(), &WarpRenders::failed, [&] { ++failed; });
    processEventsUntil([] { return false; }, std::chrono::milliseconds{500});
    CHECK(rendered == 0);
    CHECK(failed <= 1);
    CHECK(projectState(*warp.rig.controller).at("warpErrors").size() == 1);

    std::filesystem::permissions(cache, std::filesystem::perms::owner_all);
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1920)}});
    warp.rig.run("export.mix", {{"path", warp.rig.path("mix.wav").string()}});
    CHECK_FALSE(projectState(*warp.rig.controller).contains("warpErrors"));
}

TEST_CASE("a warped clip plays its cached render after a move, an undo and a reopen") {
    WarpRig warp({0.5, 1.0});
    const auto waitForRender = [&] { return processEventsUntil([&] { return warp.playsRender(); }, kRenderWait); };
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    REQUIRE(waitForRender());
    const std::filesystem::path first = warp.playedFile();
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 2000)}});
    REQUIRE(processEventsUntil([&] { return warp.playsRender() && warp.playedFile() != first; }, kRenderWait));

    warp.rig.run("project.undo");
    CHECK(processEventsUntil([&] { return warp.playedFile() == first; }, kRenderWait));
    warp.rig.run("clip.move", {{"clip", warp.clip}, {"start", 1920}});
    CHECK(processEventsUntil([&] { return warp.playedFile() == first; }, kRenderWait));

    warp.rig.run("project.saveAs", {{"path", warp.rig.path("Cached").string()}});
    warp.rig.run("project.new");
    warp.rig.run("project.open", {{"path", warp.rig.path("Cached.erk").string()}});
    CHECK(waitForRender());
}

TEST_CASE("an export and a compare wait only for the warped clips they play") {
    WarpRig warp({0.52, 0.99, 1.5});
    const std::string broken = warp.rig.run("track.addAudio", {{"name", "Broken"}}).at("id");
    writeWav(warp.rig.path("broken.wav"), {plucks({0.5, 1.0}, 3.0)}, kRate);
    const std::string brokenClip =
        warp.rig.run("clip.import", {{"track", broken}, {"path", warp.rig.path("broken.wav").string()}, {"at", 0}})
            .at("id");
    const auto& brokenAudio = std::get<emerick::model::AudioClip>(
        *warp.rig.controller->project().findClip(emerick::model::ClipId{brokenClip})->clip);
    std::ofstream(audioClipPath(brokenAudio, warp.rig.controller->folder()), std::ios::trunc) << "not audio";
    warp.rig.run("clip.setStretchMode", {{"clip", brokenClip}, {"mode", "poly"}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", brokenClip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});

    CHECK_NOTHROW(warp.rig.run("audio.compare", {{"clip", warp.clip}, {"grid", kSixteenth}}));
    CHECK_NOTHROW(warp.rig.run("export.stems", {{"folder", warp.rig.path("stems").string()}, {"tracks", {"Guitar"}}}));
    CHECK_THROWS_WITH(warp.rig.run("export.stems", {{"folder", warp.rig.path("all").string()}}),
                      Catch::Matchers::ContainsSubstring("cannot warp clip"));
}

TEST_CASE("a clip file rewritten at the same size renders again") {
    WarpRig warp({0.5, 1.0});
    warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "poly"}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    REQUIRE(processEventsUntil([&] { return warp.playsRender(); }, kRenderWait));
    const std::filesystem::path first = warp.playedFile();

    const std::filesystem::path file = audioClipPath(warp.audioClip(), warp.rig.controller->folder());
    const auto size = std::filesystem::file_size(file);
    const auto written = std::filesystem::last_write_time(file);
    writeWav(file, {plucks({0.25, 1.25}, 3.0)}, kRate);
    std::filesystem::last_write_time(file, written + std::chrono::seconds{2});
    REQUIRE(std::filesystem::file_size(file) == size);
    warp.rig.run("track.rename", {{"track", warp.track}, {"name", "Lead"}});
    CHECK(processEventsUntil([&] { return warp.playsRender() && warp.playedFile() != first; }, kRenderWait));
}

TEST_CASE("a copied project keeps playing its warp renders, and a save deletes the renders no clip plays") {
    WarpRig warp({0.5, 1.0});
    warp.rig.run("project.saveAs", {{"path", warp.rig.path("First").string()}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    REQUIRE(processEventsUntil([&] { return warp.playsRender(); }, kRenderWait));
    const std::filesystem::path first = warp.playedFile();
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 2000)}});
    REQUIRE(processEventsUntil([&] { return warp.playsRender() && warp.playedFile() != first; }, kRenderWait));

    int rendered = 0;
    QObject::connect(&warp.rig.controller->warpRenders(), &WarpRenders::rendered, [&] { ++rendered; });
    warp.rig.run("project.saveAs", {{"path", warp.rig.path("Second").string()}});
    const std::filesystem::path cache = warp.rig.path("Second.erk") / "cache" / "warp";
    CHECK(processEventsUntil([&] { return warp.playsRender() && warp.playedFile().parent_path() == cache; },
                             kRenderWait));
    CHECK(rendered == 0);
    const auto renders = std::filesystem::directory_iterator(cache);
    CHECK(std::distance(std::filesystem::begin(renders), std::filesystem::end(renders)) == 1);
}

TEST_CASE("a muted warped track's analysis waits for and measures its render") {
    WarpRig warp({0.5});
    warp.rig.run("track.setMute", {{"track", warp.track}, {"value", true}});
    warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "poly"}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.1, 192, 0.5, 3840)}});
    const Json first = warp.rig.run("track.analyze", {{"track", warp.track}, {"from", 0}, {"to", 1920}});
    const Json& peak = first.at("samplePeakDbfs");
    CHECK((peak.is_null() || peak.get<double>() < -40.0));
}

TEST_CASE("analyzing a track waits only for its own warp renders") {
    WarpRig warp({0.5, 1.0});
    const std::string broken = warp.rig.run("track.addAudio", {{"name", "Broken"}}).at("id");
    writeWav(warp.rig.path("broken.wav"), {plucks({0.5, 1.0}, 3.0)}, kRate);
    const std::string brokenClip =
        warp.rig.run("clip.import", {{"track", broken}, {"path", warp.rig.path("broken.wav").string()}, {"at", 0}})
            .at("id");
    const auto& brokenAudio = std::get<emerick::model::AudioClip>(
        *warp.rig.controller->project().findClip(emerick::model::ClipId{brokenClip})->clip);
    std::ofstream(audioClipPath(brokenAudio, warp.rig.controller->folder()), std::ios::trunc) << "not audio";
    warp.rig.run("clip.setStretchMode", {{"clip", brokenClip}, {"mode", "poly"}});
    warp.rig.run("clip.setWarpMarkers", {{"clip", brokenClip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    warp.rig.run("track.setMute", {{"track", broken}, {"value", true}});

    CHECK_NOTHROW(warp.rig.run("track.analyze", {{"track", warp.track}, {"from", 0}, {"to", 1920}}));
}

TEST_CASE("audio quantize warns about an existing marker it drops") {
    emerick::model::AudioClip clip;
    clip.length = 7680;
    clip.warp = {{.srcSec = 1.0, .tick = 500}};
    const std::vector<ClipOnset> onsets{
        {.id = "o500", .srcSec = 0.5, .timelineSec = 0.5, .tick = 960, .strength = 1.0, .confidence = 1.0}};
    const WarpPlan plan =
        planQuantize(clip, onsets, {}, {.grid = {.step = kSixteenth, .swing = 50.0}, .strength = 0.0});
    CHECK(plan.markers.size() == 1);
    REQUIRE(plan.warnings.size() == 1);
    CHECK_THAT(plan.warnings.front(), Catch::Matchers::ContainsSubstring("m1000 is dropped"));
}

TEST_CASE("a project keeps its warp markers and stretch modes through save and load") {
    WarpRig warp({0.5, 1.0});
    warp.rig.run("clip.setWarpMarkers", {{"clip", warp.clip}, {"markers", markers(0.5, 1000, 1.0, 1900)}});
    warp.rig.run("clip.setStretchMode", {{"track", warp.track}, {"mode", "slice"}});
    warp.rig.run("clip.setStretchMode", {{"clip", warp.clip}, {"mode", "poly"}});
    warp.rig.run("project.saveAs", {{"path", warp.rig.path("Warped").string()}});
    warp.rig.run("project.new");
    warp.rig.run("project.open", {{"path", warp.rig.path("Warped.erk").string()}});
    const Json clip = warp.clipState();
    CHECK(clip.at("stretchMode") == "poly");
    CHECK(warp.rig.registry.currentChoice("clip.setStretchMode", {{"track", QString::fromStdString(warp.track)}}) ==
          "slice");
    CHECK(clip.at("warpMarkers").at(0).at("tick") == 1000);
    CHECK(clip.at("warpMarkers").at(1).at("srcSec").get<double>() == Approx(1.0));
}
