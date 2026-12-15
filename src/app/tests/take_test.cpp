#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

constexpr core::Frames kPass = 48000;

struct CycleRecording {
    ProjectRig rig;
    std::string track;

    CycleRecording() {
        track = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
        rig.run("track.setArm", {{"track", track}, {"value", true}});
        rig.run("cycle.set", {{"start", 0}, {"end", 1920}, {"enabled", true}});
    }

    void playAt(core::Frames frame, std::vector<std::uint8_t> bytes) {
        rig.audio->process(frame - rig.audio->processedFrames());
        rig.midi->inject(kMidiPort, bytes, rig.audio->hostTimeAt(rig.audio->processedFrames()));
    }

    void recordThreePasses() {
        rig.run("transport.record");
        CHECK(rig.controller->recordsCycleTakes());
        rig.audio->process(kBlock);
        const core::Frames start = rig.audio->processedFrames() - rig.controller->engine().position().frames;
        playAt(start + 12000, {0x90, 60, 100});
        playAt(start + 54000, {0x80, 60, 0});
        playAt(start + 60000, {0x90, 62, 90});
        playAt(start + 2 * kPass + 2000, {0x80, 62, 0});
        rig.audio->process(kBlock);
        rig.run("transport.stop");
    }

    [[nodiscard]] Json groups() const { return rig.run("take.list", {{"track", track}}).at("groups"); }
};

}  // namespace

TEST_CASE("recording with the cycle on makes one group of takes and plays the newest") {
    CycleRecording recording;
    recording.recordThreePasses();

    const Json groups = recording.groups();
    REQUIRE(groups.size() == 1);
    const Json& takes = groups[0].at("takes");
    REQUIRE(takes.size() == 3);
    CHECK(groups[0].at("active") == takes[2].at("take"));
    CHECK(takes[0].at("muted") == true);
    CHECK(takes[1].at("muted") == true);
    CHECK(takes[2].at("muted") == false);
    for (const Json& take : takes) {
        CHECK(take.at("start") == 0);
    }
    CHECK(takes[0].at("length") == 1920);
    CHECK(takes[1].at("length") == 1920);
}

TEST_CASE("recording again over a take group adds its passes to that group and plays only the newest take") {
    CycleRecording recording;
    recording.recordThreePasses();
    const Json before = recording.groups()[0];
    recording.rig.run("take.setActive", {{"group", before.at("group")}, {"take", before.at("takes")[1].at("take")}});
    recording.rig.run("transport.locate", {{"at", 0}});

    recording.recordThreePasses();

    const Json groups = recording.groups();
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].at("group") == before.at("group"));
    const Json& takes = groups[0].at("takes");
    REQUIRE(takes.size() == 6);
    CHECK(groups[0].at("active") == takes[5].at("take"));
    CHECK(std::ranges::count_if(takes, [](const Json& take) { return take.at("muted") == false; }) == 1);
    CHECK(takes[3].at("title") == "Take 4");
    CHECK(takes[5].at("title") == "Take 6");

    ProjectRig& rig = recording.rig;
    rig.run("cycle.set", {{"start", 0}, {"end", 1920}, {"enabled", false}});
    rig.run("transport.locate", {{"at", 0}});
    rig.run("transport.record");
    rig.audio->process(kBlock);
    rig.midi->inject(kMidiPort, std::vector<std::uint8_t>{0x90, 64, 100},
                     rig.audio->hostTimeAt(rig.audio->processedFrames()));
    rig.audio->process(kPass);
    rig.run("transport.stop");
    REQUIRE(rig.waitForTakes(1) == 1);
    const Json joined = recording.groups()[0].at("takes");
    REQUIRE(joined.size() == 7);
    CHECK(std::ranges::count_if(joined, [](const Json& take) { return take.at("muted") == false; }) == 1);
    CHECK(joined[6].at("muted") == false);
}

TEST_CASE("a note held across a wrap sounds at the end of one take and the start of the next") {
    CycleRecording recording;
    recording.recordThreePasses();

    const Json takes = recording.groups()[0].at("takes");
    const auto notes = [&](std::size_t take) {
        return recording.rig.run("project.clipEvents", {{"clip", takes[take].at("take")}}).at("notes");
    };
    REQUIRE(notes(0).size() == 1);
    CHECK(notes(0)[0].at("start") == 480);
    CHECK(notes(0)[0].at("length") == 1440);
    REQUIRE(notes(1).size() == 2);
    CHECK(notes(1)[0].at("start") == 0);
    CHECK(notes(1)[0].at("length") == 240);
    CHECK(notes(1)[1].at("start") == 480);
    CHECK(notes(1)[1].at("length") == 1440);
    REQUIRE(notes(2).size() == 1);
    CHECK(notes(2)[0].at("pitch") == 62);
    CHECK(notes(2)[0].at("start") == 0);
}

TEST_CASE("take actions change one group as one undo step each") {
    CycleRecording recording;
    recording.recordThreePasses();
    ProjectRig& rig = recording.rig;
    const Json before = recording.groups()[0];
    const std::string group = before.at("group");
    const std::string first = before.at("takes")[0].at("take");
    const std::string last = before.at("takes")[2].at("take");

    CHECK(rig.run("take.setActive", {{"group", group}, {"take", first}}).at("active") == first);
    CHECK(projectState(*rig.controller).at("undo") == "play take");
    rig.run("project.undo");
    CHECK(recording.groups()[0].at("active") == last);

    const Json kept = rig.run("take.keep", {{"group", group}});
    CHECK(kept.at("takes").empty());
    Json clips = projectState(*rig.controller).at("tracks").at(0).at("clips");
    REQUIRE(clips.size() == 1);
    CHECK(clips[0].at("id") == last);
    CHECK(clips[0].at("name") == before.at("takes")[2].at("title"));
    CHECK_FALSE(clips[0].contains("takeGroup"));
    CHECK(clips[0].at("muted") == false);
    rig.run("project.undo");
    CHECK(recording.groups()[0].at("takes").size() == 3);

    rig.run("selection.set", {{"clips", {first}}});
    CHECK(rig.registry.appliesTo("take.delete", {}));
    CHECK(rig.run("take.delete").at("takes").size() == 2);
    rig.run("project.undo");

    CHECK(rig.run("take.delete", {{"group", group}, {"take", last}}).at("active") == before.at("takes")[1].at("take"));
    CHECK(rig.run("take.delete", {{"group", group}, {"take", first}}).at("takes").empty());
    clips = projectState(*rig.controller).at("tracks").at(0).at("clips");
    REQUIRE(clips.size() == 1);
    CHECK_FALSE(clips[0].contains("takeGroup"));

    CHECK_THROWS_AS(rig.run("take.setActive", {{"group", "missing"}, {"take", first}}), AppError);
    CHECK_THROWS_AS(rig.run("take.keep", {{"group", group}}), AppError);
}

TEST_CASE("a recording without the cycle on makes a plain clip and no take group") {
    ProjectRig rig;
    const std::string track = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    rig.run("track.setArm", {{"track", track}, {"value", true}});
    rig.run("transport.record");
    rig.audio->process(kBlock);
    rig.midi->inject(kMidiPort, std::vector<std::uint8_t>{0x90, 60, 100},
                     rig.audio->hostTimeAt(rig.audio->processedFrames()));
    rig.audio->process(kPass);
    rig.run("transport.stop");
    REQUIRE(rig.waitForTakes(1) == 1);

    const Json clips = projectState(*rig.controller).at("tracks").at(0).at("clips");
    REQUIRE(clips.size() == 1);
    CHECK_FALSE(clips[0].contains("takeGroup"));
    CHECK(rig.run("take.list").at("groups").empty());
}

TEST_CASE("recording while playing past the cycle end makes a plain clip") {
    CycleRecording recording;
    ProjectRig& rig = recording.rig;
    rig.run("transport.locate", {{"at", 3840}});
    rig.run("transport.play");
    rig.audio->process(kBlock);
    rig.run("transport.record");
    CHECK_FALSE(rig.controller->recordsCycleTakes());
    rig.audio->process(kBlock);
    rig.midi->inject(kMidiPort, std::vector<std::uint8_t>{0x90, 60, 100},
                     rig.audio->hostTimeAt(rig.audio->processedFrames()));
    rig.audio->process(kPass);
    rig.run("transport.stop");
    REQUIRE(rig.waitForTakes(1) == 1);

    const Json clips = projectState(*rig.controller).at("tracks").at(0).at("clips");
    REQUIRE(clips.size() == 1);
    CHECK_FALSE(clips[0].contains("takeGroup"));
}

TEST_CASE("recording from outside the cycle starts at the cycle start") {
    ProjectRig rig;
    const std::string track = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    rig.run("track.setArm", {{"track", track}, {"value", true}});
    rig.run("cycle.set", {{"start", 1920}, {"end", 3840}, {"enabled", true}});
    rig.run("transport.locate", {{"at", 0}});

    rig.run("transport.record");
    CHECK(rig.controller->positionTicks() >= 1920);
    rig.run("transport.stop");
}
