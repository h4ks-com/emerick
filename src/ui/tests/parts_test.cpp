#include <QTest>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "main_window.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

constexpr core::Ticks kBeat = 960;
constexpr int kWaitMs = 20000;

QString qid(const std::string& id) { return QString::fromStdString(id); }

QQuickItem* inParts(const MainWindow& main, const QString& objectName) {
    QQuickItem* found = nullptr;
    processUntil([&] {
        found = MainWindow::find(main.window->contentItem(), objectName);
        return found != nullptr;
    });
    REQUIRE(found != nullptr);
    return found;
}

const model::Marker& markerOf(const MainWindow& main, const std::string& id) {
    const auto& markers = main.rig.controller->project().document().markers;
    return *std::ranges::find(markers, id, [](const model::Marker& marker) { return marker.id.value; });
}

struct Song {
    std::string calm;
    std::string fight;
};

Song addSong(MainWindow& main) {
    while (!main.rig.controller->project().document().markers.empty()) {
        main.rig.run("marker.delete", {{"marker", main.rig.controller->project().document().markers.front().id.value}});
    }
    main.rig.run("project.setTempo", {{"bpm", 60}});
    Song song;
    song.calm = main.rig.run("marker.add", {{"at", 0}, {"length", 4 * kBeat}, {"name", "Calm"}}).at("id");
    song.fight = main.rig.run("marker.add", {{"at", 16 * kBeat}, {"length", 4 * kBeat}, {"name", "Fight"}}).at("id");
    main.rig.run("part.addTrigger", {{"part", "Fight"}, {"event", "combat"}, {"from", "Calm"}});
    return song;
}

void stopPlayback(MainWindow& main) {
    main.rig.run("transport.stop");
    REQUIRE(processUntil([&] { return !main.rig.controller->playing(); }));
    MainWindow::settle();
}

void openParts(MainWindow& main) {
    if (!main.rig.nav.partsOpen()) {
        QTest::keyClick(main.window, Qt::Key_G);
        REQUIRE(processUntil([&] { return main.rig.nav.partsOpen(); }));
    }
}

}  // namespace

TEST_CASE("G swaps the track list for the parts view and its header button swaps it back") {
    MainWindow& main = MainWindow::instance();
    REQUIRE(MainWindow::find(main.window->contentItem(), "tracks") != nullptr);
    CHECK(MainWindow::find(main.window->contentItem(), "parts") == nullptr);

    QTest::keyClick(main.window, Qt::Key_G);
    REQUIRE(processUntil([&] { return main.rig.nav.partsOpen(); }));
    CHECK(processUntil([&] { return MainWindow::find(main.window->contentItem(), "parts") != nullptr; }));
    CHECK(MainWindow::find(main.window->contentItem(), "tracks") == nullptr);

    main.click(main.item("view.toggleParts"));
    CHECK(processUntil([&] { return !main.rig.nav.partsOpen(); }));
    CHECK(processUntil([&] { return MainWindow::find(main.window->contentItem(), "parts") == nullptr; }));
    MainWindow::settle();
}

TEST_CASE("the parts view with no parts tells you how to make one") {
    MainWindow& main = MainWindow::instance();
    openParts(main);
    const QString text = inParts(main, "parts.empty")->property("text").toString();
    CHECK(text.contains("right-click a marker"));
    CHECK(text.contains("Make part"));
}

TEST_CASE("a pad click plays its part, and the pad shows playing, and a queued pad shows its countdown") {
    MainWindow& main = MainWindow::instance();
    const Song song = addSong(main);
    openParts(main);

    CHECK_FALSE(main.rig.controller->playing());
    main.click(inParts(main, "part.play:" + qid(song.calm)));
    CHECK(main.rig.controller->playing());
    CHECK(main.rig.registry.state("parts").at("playing") == song.calm);
    CHECK(processUntil([&] { return inParts(main, "part:" + qid(song.calm))->property("playing").toBool(); }));
    CHECK_FALSE(inParts(main, "part:" + qid(song.fight))->property("playing").toBool());
    QQuickItem* progress = inParts(main, "part.progress:" + qid(song.calm));
    const double reached = progress->width();
    CHECK(processUntil([&] { return progress->width() > reached; }));

    main.click(inParts(main, "part.play:" + qid(song.fight)));
    QQuickItem* fight = inParts(main, "part:" + qid(song.fight));
    CHECK(processUntil([&] { return fight->property("queued").toBool(); }));
    CHECK_FALSE(inParts(main, "part:" + qid(song.calm))->property("queued").toBool());
    CHECK(main.rig.registry.state("parts").at("queued").at("part") == song.fight);
    CHECK(fight->property("part").toMap().value("queuedIn").toString().startsWith("in "));

    CHECK(processUntil([&] { return fight->property("playing").toBool(); }, kWaitMs));
    CHECK_FALSE(fight->property("queued").toBool());
    stopPlayback(main);
}

TEST_CASE("an event button sends the event and shows where playback moves") {
    MainWindow& main = MainWindow::instance();
    const Song song = addSong(main);
    openParts(main);
    main.rig.run("part.play", {{"part", song.calm}});
    REQUIRE(main.rig.controller->playing());

    main.click(inParts(main, "part.event:combat"));
    CHECK(main.rig.registry.state("parts").at("queued").at("part") == song.fight);
    CHECK(inParts(main, "parts.eventResult")->property("text").toString() == "Playing Fight next");
    stopPlayback(main);
}

TEST_CASE("the add trigger form adds a trigger to its part, and a trigger line's button removes it") {
    MainWindow& main = MainWindow::instance();
    const Song song = addSong(main);
    openParts(main);
    CHECK(markerOf(main, song.calm).triggers.empty());

    main.click(inParts(main, "part.addTrigger:" + qid(song.calm)));
    QQuickItem* event = inParts(main, "part.addTrigger:event");
    event->setProperty("text", "peace");
    main.click(inParts(main, "part.addTrigger:submit"));

    REQUIRE(markerOf(main, song.calm).triggers.size() == 1);
    const model::PartTrigger& added = markerOf(main, song.calm).triggers.front();
    CHECK(added.event == "peace");
    CHECK_FALSE(added.from);
    CHECK(added.when == core::PartSync::bar);
    CHECK(
        processUntil([&] { return MainWindow::find(main.window->contentItem(), "part.addTrigger:event") == nullptr; }));

    main.click(inParts(main, "part.removeTrigger:" + qid(song.calm) + ":peace:"));
    CHECK(markerOf(main, song.calm).triggers.empty());
    MainWindow::settle();
}

TEST_CASE("the add follow form adds a follow action to its part, and its line's button removes it") {
    MainWindow& main = MainWindow::instance();
    const Song song = addSong(main);
    openParts(main);
    CHECK(markerOf(main, song.calm).follows.empty());

    main.click(inParts(main, "part.addFollow:" + qid(song.calm)));
    QQuickItem* chance = inParts(main, "part.addFollow:chance");
    chance->setProperty("text", "4");
    main.click(inParts(main, "part.addFollow:submit"));

    REQUIRE(markerOf(main, song.calm).follows.size() == 1);
    const model::PartFollow& added = markerOf(main, song.calm).follows.front();
    CHECK(added.to.value == song.calm);
    CHECK(added.chance == 4);
    CHECK_FALSE(added.via);
    CHECK(
        processUntil([&] { return MainWindow::find(main.window->contentItem(), "part.addFollow:chance") == nullptr; }));

    const QString line = "part.removeFollow:" + qid(song.calm) + ":" + qid(song.calm);
    CHECK(inParts(main, line) != nullptr);
    main.click(inParts(main, line));
    CHECK(markerOf(main, song.calm).follows.empty());
    MainWindow::settle();
}

TEST_CASE("the parts view has a slider for each game parameter that sets its live value") {
    MainWindow& main = MainWindow::instance();
    openParts(main);
    main.click(inParts(main, "gameParam.add"));
    const auto& params = main.rig.controller->project().document().gameParams;
    REQUIRE(params.size() == 1);
    CHECK(params.front().name == "Parameter 1");
    const std::string danger = params.front().id.value;
    main.rig.run("gameParam.edit", {{"param", danger}, {"max", 2.0}});
    QQuickItem* slider = inParts(main, "dynamic.setParam:" + qid(danger));
    QQuickItem* handle = slider->property("handle").value<QQuickItem*>();
    REQUIRE(handle != nullptr);
    CHECK(slider->property("background").value<QQuickItem*>()->property("color") !=
          inParts(main, "parts")->property("color"));

    CHECK(params.front().defaultValue == 0.0);
    QQuickItem* defaultField = inParts(main, "gameParam.edit:" + qid(danger) + ":default");
    main.drag(defaultField, {defaultField->width(), 0});
    CHECK(params.front().defaultValue > 0.0);

    main.drag(handle, {slider->width() / 2, 0});
    CHECK(main.rig.controller->gameValue(params.front()) > 0.5);
    CHECK(processUntil(
        [&] { return slider->property("value").toDouble() == main.rig.controller->gameValue(params.front()); }));
    main.click(inParts(main, "gameParam.remove:" + qid(danger)));
    CHECK(params.empty());
    CHECK(processUntil(
        [&] { return MainWindow::find(main.window->contentItem(), "dynamic.setParam:" + qid(danger)) == nullptr; }));
    MainWindow::settle();
}