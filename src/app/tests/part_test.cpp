#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <string>

#include "project_rig.hpp"
#include "qt_app.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

constexpr core::Ticks kBeat = 960;
constexpr int kWaitMs = 8000;

}  // namespace

TEST_CASE("part.play starts a part while stopped and switches to the next one on the beat while playing") {
    ProjectRig rig;
    // At 60 BPM a beat lasts a second, so a change queued on the beat still waits when the action returns.
    rig.run("project.setTempo", {{"bpm", 60}});
    const std::string calm = rig.run("marker.add", {{"at", 0}, {"length", kBeat}, {"name", "Calm"}}).at("id");
    const std::string fight = rig.run("marker.add", {{"at", 4 * kBeat}, {"length", kBeat}, {"name", "Fight"}}).at("id");
    rig.run("marker.add", {{"at", 2 * kBeat}, {"name", "Point"}});
    CHECK_THROWS_AS(rig.run("part.play", {{"part", "Point"}}), AppError);
    CHECK_THROWS_AS(rig.run("part.play", {{"part", "Nowhere"}}), AppError);
    CHECK_THROWS_AS(rig.run("part.play", {{"part", "Calm"}, {"when", "soon"}}), AppError);
    CHECK_FALSE(rig.controller->playing());
    CHECK(rig.registry.appliesTo("part.play", {{"marker", QString::fromStdString(calm)}}));
    CHECK_FALSE(rig.registry.appliesTo("part.play", {{"part", "Point"}}));

    CHECK(rig.run("part.play", {{"marker", calm}}).at("playing") == calm);
    CHECK(rig.controller->playing());
    CHECK(rig.registry.state("parts").at("queued").is_null());

    const Json queued = rig.run("part.play", {{"part", fight}, {"when", "beat"}});
    CHECK(queued.at("queued").at("part") == fight);
    CHECK(queued.at("queued").at("at").at("ticks") == kBeat);
    CHECK(processUntil([&] { return rig.registry.state("parts").at("playing") == fight; }, kWaitMs));
    CHECK(rig.registry.state("parts").at("queued").is_null());
    CHECK(processUntil([&] { return rig.controller->positionTicks() > 4 * kBeat + kBeat / 2; }, kWaitMs));
    CHECK(processUntil([&] { return rig.controller->positionTicks() < 4 * kBeat + kBeat / 2; }, kWaitMs));
    CHECK(rig.registry.state("parts").at("playing") == fight);
    rig.run("transport.stop");
}

TEST_CASE("part.event follows the trigger for the playing part, and triggers edit as undo steps") {
    ProjectRig rig;
    rig.run("project.setTempo", {{"bpm", 60}});
    const std::string calm = rig.run("marker.add", {{"at", 0}, {"length", kBeat}, {"name", "Calm"}}).at("id");
    const std::string fight = rig.run("marker.add", {{"at", 4 * kBeat}, {"length", kBeat}, {"name", "Fight"}}).at("id");
    const Json added = rig.run("part.addTrigger", {{"part", "Fight"}, {"event", "combat"}, {"from", "Calm"}});
    CHECK(added.at("triggers").at(0).at("from") == calm);
    CHECK(added.at("triggers").at(0).at("when") == "bar");
    CHECK_THROWS_AS(rig.run("part.addTrigger", {{"part", "Calm"}, {"event", "combat"}, {"from", "Calm"}}), AppError);
    rig.run("part.addTrigger", {{"part", "Calm"}, {"event", "peace"}, {"when", "beat"}});

    CHECK(rig.run("part.event", {{"event", "peace"}}).at("moved") == true);
    CHECK(rig.controller->playing());
    CHECK(rig.run("part.event", {{"event", "peace"}}).at("moved") == false);
    CHECK(rig.run("part.event", {{"event", "dance"}}).at("moved") == false);
    const Json combat = rig.run("part.event", {{"event", "combat"}});
    CHECK(combat.at("moved") == true);
    CHECK(combat.at("queued").at("part") == fight);
    CHECK(processUntil([&] { return rig.registry.state("parts").at("playing") == fight; }, kWaitMs));
    rig.run("transport.stop");

    rig.run("part.removeTrigger", {{"part", "Calm"}, {"event", "peace"}});
    CHECK(rig.run("part.event", {{"event", "peace"}}).at("moved") == false);
    rig.run("project.undo");
    rig.run("project.undo");
    rig.run("project.undo");
    CHECK(rig.controller->project().document().markers[1].triggers.empty());
}

TEST_CASE("the queued part is the engine's target, so a fill a follow action plays queues the part after it") {
    ProjectRig rig;
    rig.run("project.setTempo", {{"bpm", 60}});
    rig.run("marker.add", {{"at", 0}, {"length", kBeat}, {"name", "Calm"}});
    const std::string fill =
        rig.run("marker.add", {{"at", 2 * kBeat}, {"length", 2 * kBeat}, {"name", "Fill"}, {"role", "fill"}}).at("id");
    const std::string fight = rig.run("marker.add", {{"at", 5 * kBeat}, {"length", kBeat}, {"name", "Fight"}}).at("id");
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Fight"}, {"via", "Fill"}});

    rig.run("part.play", {{"part", "Calm"}});
    const auto queued = [&] { return rig.registry.state("parts").at("queued"); };
    CHECK(processUntil([&] { return !queued().is_null() && queued().at("part") == fight; }, kWaitMs));
    CHECK(rig.registry.state("parts").at("playing") == fill);
    CHECK(rig.controller->queuedPart()->value == fight);
    rig.run("transport.stop");
    CHECK(processUntil([&] { return !rig.controller->queuedPart(); }, kWaitMs));
}

TEST_CASE("part.addFollow and part.removeFollow edit a part's follow actions as undo steps") {
    ProjectRig rig;
    const std::string calm = rig.run("marker.add", {{"at", 0}, {"length", kBeat}, {"name", "Calm"}}).at("id");
    const std::string fight = rig.run("marker.add", {{"at", 4 * kBeat}, {"length", kBeat}, {"name", "Fight"}}).at("id");
    rig.run("marker.add", {{"at", 8 * kBeat}, {"name", "Point"}});

    const Json added = rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Fight"}, {"chance", 3}});
    CHECK(added.at("follows").at(0) == Json{{"to", fight}, {"chance", 3}, {"via", nullptr}});
    rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Fight"}});
    CHECK(rig.run("part.addFollow", {{"marker", calm}, {"to", "Calm"}, {"chance", 0}}).at("follows").size() == 2);
    CHECK_THROWS_AS(rig.run("part.addFollow", {{"part", "Calm"}, {"to", "Point"}}), AppError);
    CHECK_THROWS_AS(rig.run("part.addFollow", {{"part", "Calm"}}), AppError);

    CHECK(rig.run("part.removeFollow", {{"part", "Calm"}, {"to", "Fight"}}).at("follows").size() == 1);
    rig.run("project.undo");
    CHECK(rig.controller->project().document().markers[0].follows.size() == 2);
    CHECK(rig.run("part.removeFollow", {{"part", "Calm"}, {"to", "Calm"}}).at("follows").size() == 1);
}

TEST_CASE("the live state follows the transport and the parts, and its revision moves only when the document changes") {
    ProjectRig rig;
    rig.run("project.setTempo", {{"bpm", 120}});
    const std::string calm = rig.run("marker.add", {{"at", 0}, {"length", 4 * kBeat}, {"name", "Calm"}}).at("id");
    const Json before = rig.registry.state("live");
    CHECK(before.at("tempo").at("bpm") == 120);
    CHECK_FALSE(before.at("playing").get<bool>());
    CHECK(before.at("parts").at("playing") == calm);

    const Json document = rig.run("project.document");
    CHECK(document.at("revision") == before.at("revision"));
    CHECK(document.at("document").at("markers").size() == 1);
    CHECK(document.at("folder") == rig.controller->folder().string());

    rig.run("part.play", {{"marker", calm}});
    CHECK(processUntil([&] { return rig.registry.state("live").at("position").at("ticks").get<int>() > 0; }, kWaitMs));
    CHECK(rig.registry.state("live").at("playing").get<bool>());
    rig.run("transport.stop");
    CHECK(rig.registry.state("live").at("revision") == before.at("revision"));

    rig.run("marker.add", {{"at", 8 * kBeat}, {"length", kBeat}, {"name", "Fight"}});
    CHECK(rig.registry.state("live").at("revision").get<std::uint64_t>() > before.at("revision").get<std::uint64_t>());
}
