#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/engine/part_change.hpp"
#include "project_rig.hpp"

using Catch::Approx;
using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

// At the default 120 BPM in 4/4 a bar lasts 2 seconds.
constexpr core::Ticks kBar = 3840;
constexpr core::Frames kBarFrames = 96000;

std::string barAt(int bar) { return std::format("{}.1.0", bar); }

std::string addPart(const ProjectRig& rig, const std::string& name, int bar, const std::string& role,
                    core::Ticks length = kBar) {
    return rig.run("marker.add", {{"at", barAt(bar)}, {"length", length}, {"name", name}, {"role", role}}).at("id");
}

void addClip(const ProjectRig& rig, const std::string& track, const std::string& name, int bar,
             const std::vector<float>& samples) {
    writeWav(rig.path(name + ".wav"), {samples}, kRate);
    rig.run("clip.import", {{"track", track}, {"path", rig.path(name + ".wav").string()}, {"at", barAt(bar)}});
}

std::vector<float> sine(double hz) {
    std::vector<float> samples(static_cast<std::size_t>(kBarFrames));
    for (std::size_t frame = 0; frame < samples.size(); ++frame) {
        samples[frame] =
            static_cast<float>(0.5 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(frame) / kRate));
    }
    return samples;
}

struct Song {
    std::string calm;
    std::string fill;
    std::string fight;
};

// Each part plays its own level, so the mix tells which part plays.
Song addSong(const ProjectRig& rig) {
    const std::string music = rig.run("track.addAudio", {{"name", "Music"}}).at("id");
    Song song;
    song.calm = addPart(rig, "Calm", 1, "loop");
    song.fill = addPart(rig, "Fill", 3, "fill");
    song.fight = addPart(rig, "Fight", 5, "loop");
    addClip(rig, music, "calm", 1, std::vector<float>(kBarFrames, 0.1F));
    addClip(rig, music, "fill", 3, std::vector<float>(kBarFrames, 0.2F));
    addClip(rig, music, "fight", 5, std::vector<float>(kBarFrames, 0.3F));
    rig.run("part.addTrigger", {{"part", "Fight"}, {"event", "combat"}, {"from", "Calm"}, {"via", "Fill"}});
    rig.run("part.addTrigger", {{"part", "Calm"}, {"event", "peace"}, {"from", "Fight"}});
    return song;
}

std::vector<float> leftChannel(const std::filesystem::path& file) { return readAudio(file).channels.at(0); }

float sampleAt(const std::vector<float>& samples, double seconds) {
    return samples.at(static_cast<std::size_t>(std::llround(seconds * kRate)));
}

}  // namespace

TEST_CASE(
    "dynamic.simulate plays the parts the events lead to, through a via fill, and an event without a trigger "
    "changes nothing") {
    ProjectRig rig;
    const Song song = addSong(rig);
    const std::filesystem::path file = rig.path("session.wav");
    const Json result = rig.run("dynamic.simulate", {{"path", file.string()},
                                                     {"start", "Calm"},
                                                     {"seconds", 10},
                                                     {"events",
                                                      {{{"at", 1.0}, {"event", "combat"}},
                                                       {{"at", "3.3.0"}, {"event", "dance"}},
                                                       {{"at", 7}, {"event", "peace"}}}}});

    const Json expected = Json::array({{{"seconds", 0.0}, {"part", song.calm}},
                                       {{"seconds", 2.0}, {"part", song.fill}},
                                       {{"seconds", 4.0}, {"part", song.fight}},
                                       {{"seconds", 8.0}, {"part", song.calm}}});
    CHECK(result.at("timeline") == expected);

    const std::vector<float> mix = leftChannel(file);
    REQUIRE(mix.size() == 10 * static_cast<std::size_t>(kRate));
    const float calm = sampleAt(mix, 1.0);
    REQUIRE(calm > 0.0F);
    CHECK(mix.at(kBarFrames - 1) == Approx(calm));
    CHECK(mix.at(kBarFrames) == Approx(2 * calm));
    CHECK(sampleAt(mix, 3.0) == Approx(2 * calm));
    CHECK(sampleAt(mix, 5.0) == Approx(3 * calm));
    CHECK(sampleAt(mix, 7.0) == Approx(3 * calm));
    CHECK(sampleAt(mix, 9.0) == Approx(calm));

    CHECK_THROWS_AS(rig.run("dynamic.simulate", {{"path", file.string()}, {"start", "Calm"}, {"seconds", -1}}),
                    AppError);
    CHECK_THROWS_AS(
        rig.run("dynamic.simulate", {{"path", file.string()}, {"start", "Calm"}, {"events", {{{"event", "combat"}}}}}),
        AppError);
}

TEST_CASE("export.mix and export.stems render only the range from and to or a part give") {
    ProjectRig rig;
    addSong(rig);
    const std::filesystem::path whole = rig.path("whole.wav");
    rig.run("export.mix", {{"path", whole.string()}});
    CHECK(leftChannel(whole).size() == 5 * kBarFrames);

    const std::filesystem::path range = rig.path("range.wav");
    rig.run("export.mix", {{"path", range.string()}, {"from", barAt(3)}, {"to", barAt(6)}});
    const std::vector<float> ranged = leftChannel(range);
    REQUIRE(ranged.size() == 3 * kBarFrames);
    const float fill = sampleAt(ranged, 1.0);
    REQUIRE(fill > 0.0F);
    CHECK(sampleAt(ranged, 3.0) == 0.0F);
    CHECK(sampleAt(ranged, 5.0) == Approx(1.5 * fill));

    const std::filesystem::path part = rig.path("fight.wav");
    rig.run("export.mix", {{"path", part.string()}, {"part", "Fight"}});
    const std::vector<float> fight = leftChannel(part);
    REQUIRE(fight.size() == kBarFrames);
    CHECK(fight.front() == Approx(1.5 * fill));

    const std::filesystem::path folder = rig.path("stems");
    const Json stems = rig.run("export.stems", {{"folder", folder.string()}, {"part", "Fill"}});
    CHECK(stems.at("end").at("ticks") == 3 * kBar);
    CHECK(leftChannel(folder / "Music.wav").size() == kBarFrames);

    CHECK_THROWS_AS(rig.run("export.mix", {{"path", range.string()}, {"from", barAt(4)}, {"to", barAt(2)}}), AppError);
}

TEST_CASE(
    "dynamic.check finds parts off the bar grid, unreachable parts, dead ends, a via that is no fill and clicks") {
    ProjectRig rig;
    const std::string music = rig.run("track.addAudio", {{"name", "Music"}}).at("id");
    addPart(rig, "Calm", 1, "loop");
    const std::string fight = addPart(rig, "Fight", 3, "loop");
    addClip(rig, music, "calm", 1, sine(440));
    addClip(rig, music, "fight", 3, sine(440));
    rig.run("part.addTrigger", {{"part", "Fight"}, {"event", "combat"}, {"from", "Calm"}});
    rig.run("part.addTrigger", {{"part", "Calm"}, {"event", "peace"}, {"from", "Fight"}});

    const Json clean = rig.run("dynamic.check");
    CHECK(clean.at("ok") == true);
    CHECK(clean.at("issues").empty());

    const std::string odd = addPart(rig, "Odd", 5, "loop", kBar + kBar / 2);
    // A quarter period over at the loop's end, so it wraps from a peak to zero.
    const std::string buzz = addPart(rig, "Buzz", 8, "loop");
    addClip(rig, music, "buzz", 8, sine(330.125));
    rig.run("part.addTrigger", {{"part", "Buzz"}, {"event", "buzz"}, {"from", "Calm"}, {"via", "Fight"}});
    rig.run("part.addTrigger", {{"part", "Calm"}, {"event", "calm"}, {"from", "Buzz"}});

    const Json checked = rig.run("dynamic.check");
    CHECK(checked.at("ok") == false);
    std::vector<std::pair<std::string, std::string>> found;
    for (const Json& issue : checked.at("issues")) {
        found.emplace_back(issue.at("kind"), issue.at("part"));
    }
    const std::vector<std::pair<std::string, std::string>> expected{{"length", odd},  {"unreachable", odd},
                                                                    {"deadEnd", odd}, {"viaNotFill", fight},
                                                                    {"click", buzz},  {"click", buzz}};
    CHECK(found == expected);
    CHECK(checked.at("issues").at(3).at("severity") == "low");
    CHECK(checked.at("issues").at(1).at("severity") == "high");
}

TEST_CASE("dynamic.simulate jumps at the exact frame of a now event and sends same frame events one after another") {
    ProjectRig rig;
    const Song song = addSong(rig);
    rig.run("part.addTrigger", {{"part", "Fight"}, {"event", "rush"}, {"from", "Calm"}, {"when", "now"}});
    const std::filesystem::path file = rig.path("rush.wav");
    // 1.1 s falls inside a render block, so only a block that the cue splits there jumps on that frame.
    constexpr core::Frames kRushFrame = 52800;
    const Json result = rig.run(
        "dynamic.simulate",
        {{"path", file.string()},
         {"start", "Calm"},
         {"seconds", 5},
         {"events",
          {{{"at", 1.1}, {"event", "rush"}}, {{"at", 1.1}, {"event", "peace"}}, {{"at", 9}, {"event", "combat"}}}}});

    const Json expected = Json::array({{{"seconds", 0.0}, {"part", song.calm}},
                                       {{"seconds", 1.1}, {"part", song.fight}},
                                       {{"seconds", 3.1}, {"part", song.calm}}});
    CHECK(result.at("timeline") == expected);

    const std::vector<float> mix = leftChannel(file);
    REQUIRE(mix.size() == 5 * static_cast<std::size_t>(kRate));
    const float calm = sampleAt(mix, 0.5);
    REQUIRE(calm > 0.0F);
    CHECK(mix.at(kRushFrame - 1) == Approx(calm));
    // Calm fades out over the declick on top of Fight from the jump on, so the cut never clicks.
    CHECK(mix.at(kRushFrame) == Approx(4 * calm));
    CHECK(mix.at(kRushFrame + engine::kDeclickFrames) == Approx(3 * calm));
    CHECK(sampleAt(mix, 4.0) == Approx(calm));
}

TEST_CASE("dynamic.simulate plays follow actions with no event, through a via fill, and never one with no chance") {
    ProjectRig rig;
    const Song song = addSong(rig);
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Fight"}, {"via", "Fill"}});
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Calm"}, {"chance", 0}});
    rig.run("part.addFollow", {{"part", "Fight"}, {"to", "Calm"}});
    const std::filesystem::path file = rig.path("endless.wav");
    const Json result = rig.run("dynamic.simulate", {{"path", file.string()}, {"start", "Calm"}, {"seconds", 9}});

    const Json expected = Json::array({{{"seconds", 0.0}, {"part", song.calm}},
                                       {{"seconds", 2.0}, {"part", song.fill}},
                                       {{"seconds", 4.0}, {"part", song.fight}},
                                       {{"seconds", 6.0}, {"part", song.calm}},
                                       {{"seconds", 8.0}, {"part", song.fill}}});
    CHECK(result.at("timeline") == expected);
}

TEST_CASE("a follow action into a part that does not loop plays it once and runs on past its end") {
    ProjectRig rig;
    const Song song = addSong(rig);
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Fill"}});
    const Json result =
        rig.run("dynamic.simulate", {{"path", rig.path("once.wav").string()}, {"start", "Calm"}, {"seconds", 9}});

    const Json expected = Json::array({{{"seconds", 0.0}, {"part", song.calm}},
                                       {{"seconds", 2.0}, {"part", song.fill}},
                                       {{"seconds", 4.0}, {"part", nullptr}},
                                       {{"seconds", 6.0}, {"part", song.fight}},
                                       {{"seconds", 8.0}, {"part", nullptr}}});
    CHECK(result.at("timeline") == expected);
}

TEST_CASE("dynamic.simulate with a seed draws the same follow actions every time") {
    ProjectRig rig;
    const Song song = addSong(rig);
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Calm"}});
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Fight"}});
    rig.run("part.addFollow", {{"part", "Fight"}, {"to", "Calm"}});
    const auto timeline = [&](int seed) {
        return rig
            .run("dynamic.simulate",
                 {{"path", rig.path("seeded.wav").string()}, {"start", "Calm"}, {"seconds", 40}, {"seed", seed}})
            .at("timeline");
    };
    const Json first = timeline(1);
    CHECK(first == timeline(1));
    CHECK(first != timeline(2));
    for (const Json& entry : first) {
        CHECK((entry.at("part") == song.calm || entry.at("part") == song.fight));
    }
}

TEST_CASE("dynamic.check renders the seam of a follow action with a chance and none of one without") {
    ProjectRig rig;
    const std::string music = rig.run("track.addAudio", {{"name", "Music"}}).at("id");
    addPart(rig, "Calm", 1, "loop");
    addPart(rig, "Buzz", 3, "loop");
    addClip(rig, music, "calm", 1, sine(440));
    // A quarter period over at the loop's end, so it leaves from a peak and clicks into any part.
    addClip(rig, music, "buzz", 3, sine(330.125));
    rig.run("part.addTrigger", {{"part", "Buzz"}, {"event", "buzz"}, {"from", "Calm"}});
    const auto clicks = [&](const std::string& containing) {
        const Json issues = rig.run("dynamic.check").at("issues");
        return std::ranges::count_if(issues, [&](const Json& issue) {
            return issue.at("kind") == "click" && issue.at("message").get<std::string>().contains(containing);
        });
    };
    CHECK(clicks("where it loops") == 1);

    rig.run("part.addFollow", {{"part", "Buzz"}, {"to", "Calm"}, {"chance", 0}});
    CHECK(clicks("by follow") == 0);
    CHECK(clicks("where it loops") == 1);
    rig.run("part.addFollow", {{"part", "Buzz"}, {"to", "Calm"}, {"chance", 1}});
    CHECK(clicks("by follow") == 1);
    CHECK(clicks("where it loops") == 0);
}

TEST_CASE("game parameter and param lane actions edit the project as undo steps and refuse bad values") {
    ProjectRig rig;
    const std::string music = rig.run("track.addAudio", {{"name", "Music"}}).at("id");
    const Json danger = rig.run("gameParam.add", {{"name", "danger"}, {"default", 0.25}});
    CHECK(danger.at("min") == 0.0);
    CHECK(danger.at("max") == 1.0);
    CHECK(danger.at("value") == 0.25);
    CHECK_THROWS_AS(rig.run("gameParam.add", {{"name", "danger"}}), AppError);
    CHECK_THROWS_AS(rig.run("gameParam.add", {{"name", "wide"}, {"min", 2}, {"max", 1}}), AppError);
    CHECK_THROWS_AS(rig.run("gameParam.add", {{"name", "off"}, {"default", 5}}), AppError);
    rig.run("gameParam.edit", {{"param", "danger"}, {"name", "threat"}, {"max", 2.0}});
    CHECK(rig.run("gameParam.edit", {{"param", danger.at("id")}, {"default", 1.0}}).at("name") == "threat");
    CHECK(rig.registry.state("gameParams").at("gameParams").at(0).at("max") == 2.0);

    const Json lane = rig.run("paramLane.addPoint", {{"track", music},
                                                     {"gameParam", "threat"},
                                                     {"param", "gain"},
                                                     {"at", 2.0},
                                                     {"value", -12.0},
                                                     {"curve", "smooth"}});
    const std::string first = lane.at("point");
    const Json both =
        rig.run("paramLane.addPoint",
                {{"track", music}, {"gameParam", "threat"}, {"param", "gain"}, {"at", 0.0}, {"value", 0.0}});
    CHECK(both.at("points").at(0).at("at") == 0.0);
    CHECK(both.at("points").at(1).at("id") == first);
    CHECK_THROWS_AS(
        rig.run("paramLane.addPoint",
                {{"track", music}, {"gameParam", "threat"}, {"param", "gain"}, {"at", 3.0}, {"value", 0.0}}),
        AppError);
    CHECK_THROWS_AS(
        rig.run("paramLane.addPoint",
                {{"track", music}, {"gameParam", "threat"}, {"param", "gain"}, {"at", 1.0}, {"value", 100.0}}),
        AppError);
    CHECK_THROWS_AS(rig.run("paramLane.add", {{"track", music}, {"gameParam", "threat"}, {"param", "gain"}}), AppError);
    CHECK_THROWS_AS(rig.run("paramLane.add", {{"track", music}, {"gameParam", "threat"}, {"param", "nothing"}}),
                    AppError);

    const Json moved =
        rig.run("paramLane.setPoint", {{"point", first}, {"at", 0.5}, {"value", -6.0}, {"curve", "hold"}});
    CHECK(moved.at("points").at(1).at("at") == 0.5);
    CHECK(moved.at("points").at(1).at("value") == -6.0);
    CHECK(moved.at("points").at(1).at("curve") == "hold");
    CHECK(rig.run("paramLane.removePoint", {{"point", first}}).at("points").size() == 1);
    rig.run("project.undo");
    CHECK(rig.controller->project().track(model::TrackId{music})->paramLanes.at(0).points.size() == 2);

    rig.run("paramLane.remove", {{"track", music}, {"gameParam", "threat"}, {"param", "gain"}});
    CHECK(rig.controller->project().track(model::TrackId{music})->paramLanes.empty());
    rig.run("project.undo");
    rig.run("gameParam.remove", {{"param", "threat"}});
    CHECK(rig.controller->project().document().gameParams.empty());
    CHECK(rig.controller->project().track(model::TrackId{music})->paramLanes.empty());
    rig.run("project.undo");
    CHECK(rig.controller->project().document().gameParams.size() == 1);
    CHECK(rig.controller->project().track(model::TrackId{music})->paramLanes.size() == 1);
}

TEST_CASE("dynamic.setParam sets the live value within the range, and the session starts from it") {
    ProjectRig rig;
    rig.run("gameParam.add", {{"name", "danger"}, {"default", 0.25}});
    CHECK(rig.run("dynamic.setParam", {{"param", "danger"}, {"value", 0.75}}).at("value") == 0.75);
    CHECK(rig.registry.state("gameParams").at("gameParams").at(0).at("value") == 0.75);
    CHECK_THROWS_AS(rig.run("dynamic.setParam", {{"param", "danger"}, {"value", 1.5}}), AppError);
    CHECK_THROWS_AS(rig.run("dynamic.setParam", {{"param", "calm"}, {"value", 0.5}}), AppError);
    CHECK(rig.controller->gameValue(rig.controller->project().document().gameParams.at(0)) == 0.75);
    rig.run("gameParam.edit", {{"param", "danger"}, {"max", 0.5}});
    CHECK(rig.controller->gameValue(rig.controller->project().document().gameParams.at(0)) == 0.5);
}

TEST_CASE("dynamic.simulate sweeps a game parameter through its param lane") {
    ProjectRig rig;
    addSong(rig);
    rig.run("gameParam.add", {{"name", "danger"}});
    rig.run("paramLane.add", {{"track", "Music"},
                              {"gameParam", "danger"},
                              {"param", "gain"},
                              {"points", {{{"at", 0.0}, {"value", 0.0}}, {{"at", 1.0}, {"value", -20.0}}}}});
    const std::filesystem::path file = rig.path("sweep.wav");
    rig.run("dynamic.simulate", {{"path", file.string()},
                                 {"start", "Calm"},
                                 {"seconds", 4},
                                 {"paramChanges", {{{"at", 1.0}, {"param", "danger"}, {"value", 1.0}}}}});
    const std::vector<float> mix = leftChannel(file);
    REQUIRE(mix.size() == 4 * static_cast<std::size_t>(kRate));
    const float calm = sampleAt(mix, 0.5);
    REQUIRE(calm > 0.0F);
    CHECK(sampleAt(mix, 0.9) == Approx(calm));
    CHECK(sampleAt(mix, 3.5) == Approx(0.1F * calm).margin(0.001));

    CHECK_THROWS_AS(
        rig.run("dynamic.simulate", {{"path", file.string()},
                                     {"start", "Calm"},
                                     {"paramChanges", {{{"at", 1.0}, {"param", "danger"}, {"value", 2.0}}}}}),
        AppError);
}
