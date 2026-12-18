#include <QTest>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "emerick/app/track_rows.hpp"
#include "emerick/app/wheel.hpp"
#include "main_window.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

constexpr QPoint kWheelRight{kWheelFlipsSideways ? 120 : -120, 0};

QString qid(const std::string& id) { return QString::fromStdString(id); }

const model::Track& trackOf(const MainWindow& main, const std::string& id) {
    return *main.rig.controller->project().track(model::TrackId{id});
}

QQuickItem* inMixer(const MainWindow& main, const QString& objectName) {
    QQuickItem* found = nullptr;
    processUntil([&] {
        found = MainWindow::find(main.item("mixer"), objectName);
        return found != nullptr;
    });
    REQUIRE(found != nullptr);
    return found;
}

}  // namespace

TEST_CASE("X opens the mixer, whose strips mute, solo, arm and set gain through the track actions") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    processUntil([] { return false; }, 50);

    QTest::keyClick(main.window, Qt::Key_X);
    REQUIRE(processUntil([&] { return main.rig.nav.mixerOpen(); }));

    MainWindow::settle();
    main.click(inMixer(main, "track.setMute:" + qid(vox)));
    CHECK(trackOf(main, vox).mute);
    main.click(inMixer(main, "track.setSolo:" + qid(vox)));
    CHECK(trackOf(main, vox).solo);
    main.click(inMixer(main, "track.setArm:" + qid(vox)));
    CHECK(trackOf(main, vox).armed);
    main.click(inMixer(main, "track.setArm:" + qid(vox)));

    const double gain = trackOf(main, vox).gainDb;
    QQuickItem* fader = inMixer(main, "track.setGain:" + qid(vox));
    QQuickItem* handle = fader->property("handle").value<QQuickItem*>();
    REQUIRE(handle != nullptr);
    main.drag(handle, {0, -fader->height() / 4});
    CHECK(trackOf(main, vox).gainDb > gain);
    CHECK(main.rig.controller->project().undoName() == "set track gain");

    QQuickItem* master = inMixer(main, "track.setGain:master");
    main.drag(master->property("handle").value<QQuickItem*>(), {0, master->height() / 4});
    CHECK(main.rig.controller->project().document().masterGainDb < 0);
    CHECK(main.rig.controller->project().undoName() == "set master gain");
    main.rig.controller->project().undo();
    CHECK(main.rig.controller->project().document().masterGainDb == 0);

    CHECK(inMixer(main, "mixer.output:" + qid(vox))->property("text").toString().startsWith("Interface"));

    QQuickItem* knob = inMixer(main, "track.setPan:" + qid(vox) + ":knob");
    main.hover(knob);
    MainWindow::settle();
    main.drag(knob, {0, -40});
    CHECK(trackOf(main, vox).pan == Catch::Approx(0.2));
    CHECK(knob->property("toolTip").toString() == "Set track pan   R 20");
    CHECK(main.rig.controller->project().undoName() == "set track pan");

    main.click(main.item("view.toggleMixer"));
    CHECK(processUntil([&] { return !main.rig.nav.mixerOpen(); }));
    MainWindow::settle();
}

TEST_CASE("the mixer asks for a track only while the project has neither a track nor a bus") {
    MainWindow& main = MainWindow::instance();
    while (!main.rig.controller->project().document().tracks.empty()) {
        main.rig.run("track.remove", {{"track", main.rig.controller->project().document().tracks.front().id.value}});
    }
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();
    QQuickItem* empty = inMixer(main, "mixer.empty");
    CHECK(empty->isVisible());

    const std::string bus = main.rig.run("track.addBus", {{"name", "Mix"}}).at("id");
    MainWindow::settle();
    CHECK_FALSE(empty->isVisible());
    CHECK(inMixer(main, "track.setGain:" + qid(bus))->isVisible());
    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}

TEST_CASE("a mixer strip trim knob trims the track in one undo step, and a double click resets it to 0 dB") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();
    const auto undoBefore = main.rig.controller->project().undoName();

    QQuickItem* knob = inMixer(main, "track.setTrim:" + qid(vox) + ":knob");
    main.drag(knob, {0, -40});
    CHECK(trackOf(main, vox).trimDb == Catch::Approx(5.0));
    CHECK(knob->property("toolTip").toString() == "Set track trim   +5.0 dB");
    CHECK(main.rig.controller->project().undoName() == "set track trim");
    main.rig.run("project.undo");
    CHECK(trackOf(main, vox).trimDb == 0.0);
    CHECK(main.rig.controller->project().undoName() == undoBefore);

    main.rig.run("track.setTrim", {{"track", vox}, {"db", -12}});
    MainWindow::settle();
    QTest::mouseDClick(main.window, Qt::LeftButton, Qt::NoModifier,
                       knob->mapToScene({knob->width() / 2, knob->height() / 2}).toPoint());
    CHECK(processUntil([&] { return trackOf(main, vox).trimDb == 0.0; }));

    main.drag(main.item("track.setTrim:" + qid(vox) + ":inspector"), {-40, 0});
    CHECK(trackOf(main, vox).trimDb == Catch::Approx(-5.0));

    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}

TEST_CASE("a mixer strip adds a send from its bus picker, and a send level drag runs live and undoes in one step") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    const std::string verb = main.rig.run("track.addBus", {{"name", "Verb"}}).at("id");
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();

    QQuickItem* add = inMixer(main, "send.add:" + qid(vox));
    main.click(add);
    auto* picker = add->property("menu").value<QObject*>();
    REQUIRE(picker != nullptr);
    REQUIRE(processUntil([&] { return picker->property("opened").toBool(); }));
    QMetaObject::invokeMethod(menuItem(picker, "Verb")->property("action").value<QObject*>(), "trigger");
    REQUIRE(processUntil([&] { return !picker->property("visible").toBool(); }));
    REQUIRE(trackOf(main, vox).sends.size() == 1);
    CHECK(trackOf(main, vox).sends.front().bus == model::TrackId{verb});
    const auto undoBefore = main.rig.controller->project().undoName();
    MainWindow::settle();

    QQuickItem* level = inMixer(main, "send.setLevel:" + qid(vox) + ":" + qid(verb));
    CHECK(inMixer(main, "send.bus:" + qid(vox) + ":" + qid(verb))->property("text").toString() == "Verb");
    CHECK(level->property("displayText").toString() == "0.0");
    CHECK(level->width() >= inMixer(main, "mixer.output:" + qid(vox))->width() - 1);
    const QPointF press = level->mapToScene({level->width() / 2, level->height() / 2});
    main.send(QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::NoModifier);
    for (int step = 1; step <= 5; ++step) {
        main.send(QEvent::MouseMove, press - QPointF{8.0 * step, 0}, Qt::LeftButton, Qt::NoModifier);
    }
    CHECK(processUntil([&] { return trackOf(main, vox).sends.front().levelDb < 0.0; }));
    main.send(QEvent::MouseButtonRelease, press - QPointF{40, 0}, Qt::NoButton, Qt::NoModifier);
    MainWindow::settle();
    CHECK(main.rig.controller->project().undoName() == "set send level");
    main.rig.run("project.undo");
    CHECK(trackOf(main, vox).sends.front().levelDb == 0.0);
    CHECK(main.rig.controller->project().undoName() == undoBefore);

    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}

TEST_CASE("dragging a mixer strip's edge resizes only that strip, within its limits") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    const std::string keys = main.rig.run("track.addAudio").at("id");
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();

    QQuickItem* edge = inMixer(main, "track.setStripWidth:" + qid(vox));
    QQuickItem* strip = edge->parentItem();
    QQuickItem* other = inMixer(main, "track.setStripWidth:" + qid(keys))->parentItem();
    const double width = strip->width();
    main.drag(edge, QPointF{30, 0});
    CHECK(strip->width() == width + 30);
    CHECK(other->width() == width);
    CHECK(main.rig.registry.settingValue("view.stripWidth") == static_cast<int>(width));
    main.drag(inMixer(main, "track.setStripWidth:" + qid(vox)), QPointF{-500, 0});
    CHECK(strip->width() == 72);

    main.rig.nav.setStripWidths({});
    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}

TEST_CASE("the mixer opens showing whole strips whose faders line up, with the master strip after every bus") {
    MainWindow& main = MainWindow::instance();
    while (!main.rig.controller->project().document().tracks.empty()) {
        main.rig.run("track.remove", {{"track", main.rig.controller->project().document().tracks.front().id.value}});
    }
    const std::string plain = main.rig.run("track.addAudio").at("id");
    const std::string busy = main.rig.run("track.addAudio").at("id");
    const std::string drummer = main.rig.run("track.addMidi", {{"name", "Drummer"}}).at("id");
    main.rig.controller->project().editTrack(model::TrackId{drummer}, "load drummer", [](model::Track& track) {
        track.instrument = model::PluginSlot{.pluginId = kDrummerPluginId, .name = "Drummer"};
    });
    std::string lastBus;
    for (const char* bus : {"Room", "Echo"}) {
        lastBus = main.rig.run("track.addBus", {{"name", bus}}).at("id");
        main.rig.run("send.add", {{"track", busy}, {"bus", lastBus}});
    }
    for (const char* type : {"reverb", "delay", "chorus", "gate", "compressor", "limiter"}) {
        main.rig.run("insert.add", {{"track", busy}, {"type", type}});
    }
    main.rig.nav.setEditingInserts({});
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();
    main.window->grabWindow();

    QQuickItem* mixer = main.item("mixer");
    const auto sceneY = [](QQuickItem* item) { return item->mapToScene({0, 0}).y(); };
    for (const std::string& track : {plain, busy}) {
        QQuickItem* strip = inMixer(main, "track.select:" + qid(track) + ":strip");
        CHECK(strip->mapToItem(mixer, {0, strip->height()}).y() <= mixer->height());
        QQuickItem* arm = inMixer(main, "track.setArm:" + qid(track));
        CHECK(arm->mapToItem(mixer, {0, arm->height()}).y() <= mixer->height());
    }
    QQuickItem* plainFader = inMixer(main, "track.setGain:" + qid(plain));
    QQuickItem* busyFader = inMixer(main, "track.setGain:" + qid(busy));
    CHECK(sceneY(plainFader) == Catch::Approx(sceneY(busyFader)));
    CHECK(plainFader->height() == Catch::Approx(busyFader->height()));
    CHECK(plainFader->height() >= 64);
    CHECK(inMixer(main, "mixer.instrument:" + qid(drummer))->isVisible());
    QQuickItem* drummerFader = inMixer(main, "track.setGain:" + qid(drummer));
    CHECK(sceneY(drummerFader) == Catch::Approx(sceneY(plainFader)));
    CHECK(drummerFader->height() == Catch::Approx(plainFader->height()));

    QQuickItem* master = inMixer(main, "mixer.master");
    for (const std::string& track : {plain, busy, lastBus}) {
        QQuickItem* strip = inMixer(main, "track.select:" + qid(track) + ":strip");
        CHECK(master->mapToItem(mixer, {0, 0}).x() > strip->mapToItem(mixer, {0, 0}).x());
    }
    QQuickItem* masterFader = inMixer(main, "track.setGain:master");
    CHECK(sceneY(masterFader) == Catch::Approx(sceneY(plainFader)));
    CHECK(masterFader->height() == Catch::Approx(plainFader->height()));

    main.rig.run("track.remove", {{"track", busy}});
    MainWindow::settle();
    main.window->grabWindow();
    CHECK(sceneY(drummerFader) == Catch::Approx(sceneY(plainFader)));
    CHECK(drummerFader->height() == Catch::Approx(plainFader->height()));

    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}

TEST_CASE("the master strip adds a built-in effect from its empty slot, opens its editor and offers no plugins") {
    MainWindow& main = MainWindow::instance();
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();

    QQuickItem* slot = inMixer(main, "insert.add:master");
    main.click(slot);
    auto* picker = slot->property("menu").value<QObject*>();
    REQUIRE(picker != nullptr);
    REQUIRE(processUntil([&] { return picker->property("opened").toBool(); }));
    CHECK_FALSE(menuItem(picker, "Plugins")->property("visible").toBool());
    QMetaObject::invokeMethod(menuItem(picker, "Limiter")->property("action").value<QObject*>(), "trigger");
    REQUIRE(processUntil([&] { return !picker->property("visible").toBool(); }));
    const auto& inserts = main.rig.controller->project().document().master.inserts;
    REQUIRE(inserts.size() == 1);
    const QString limiter = qid(inserts.front().id.value);
    CHECK(main.rig.nav.editingInserts() == QStringList{limiter});
    MainWindow::settle();
    CHECK(inMixer(main, "insert.edit:" + limiter)->property("text").toString() == "Limiter");

    main.rig.run("project.undo");
    main.rig.nav.setEditingInserts({});
    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}

TEST_CASE("the piano roll, mixer and console open together leave the track list at least 40 percent of the window") {
    MainWindow& main = MainWindow::instance();
    main.rig.nav.setPianoRollOpen(true);
    main.rig.nav.setMixerOpen(true);
    main.rig.nav.setConsoleOpen(true);
    MainWindow::settle();
    QQuickItem* tracks = main.item("tracks");
    const double content = tracks->parentItem()->parentItem()->height();
    CHECK(tracks->height() >= 0.4 * content - 1);
    CHECK(main.item("pianoRoll")->height() > 0);
    CHECK(main.item("mixer")->height() > 0);

    main.rig.nav.setPianoRollOpen(false);
    main.rig.nav.setMixerOpen(false);
    main.rig.nav.setConsoleOpen(false);
    MainWindow::settle();
}

TEST_CASE("a track header pan knob pans live while dragged, undoes in one step, and a double click centers it") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    MainWindow::settle();
    QQuickItem* knob = main.item("track.setPan:" + qid(vox) + ":knob");
    const QPointF press = knob->mapToScene({knob->width() / 2, knob->height() / 2});
    const auto undoBefore = main.rig.controller->project().undoName();

    main.send(QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::NoModifier);
    for (int step = 1; step <= 5; ++step) {
        main.send(QEvent::MouseMove, press - QPointF{8.0 * step, 0}, Qt::LeftButton, Qt::NoModifier);
    }
    CHECK(processUntil([&] { return trackOf(main, vox).pan == Catch::Approx(-0.2); }));
    main.send(QEvent::MouseButtonRelease, press - QPointF{40, 0}, Qt::NoButton, Qt::NoModifier);
    MainWindow::settle();
    CHECK(knob->property("toolTip").toString() == "Set track pan   L 20");
    CHECK(main.rig.controller->project().undoName() == "set track pan");
    main.rig.run("project.undo");
    CHECK(trackOf(main, vox).pan == 0.0);
    CHECK(main.rig.controller->project().undoName() == undoBefore);

    main.rig.run("track.setPan", {{"track", vox}, {"value", 0.5}});
    MainWindow::settle();
    QTest::mouseDClick(main.window, Qt::LeftButton, Qt::NoModifier, press.toPoint());
    CHECK(processUntil([&] { return trackOf(main, vox).pan == 0.0; }));
    main.rig.run("track.setPan", {{"track", vox}, {"value", -0.5}});
    MainWindow::settle();
    QTest::mouseClick(main.window, Qt::LeftButton, Qt::AltModifier, press.toPoint());
    CHECK(processUntil([&] { return trackOf(main, vox).pan == 0.0; }));
}

TEST_CASE("dragging down across track pan knobs and then sideways pans every gathered track in one undo step") {
    MainWindow& main = MainWindow::instance();
    const std::string first = main.rig.run("track.addAudio").at("id");
    const std::string second = main.rig.run("track.addAudio").at("id");
    MainWindow::settle();
    QQuickItem* from = main.item("track.setPan:" + qid(first) + ":knob");
    const QPointF down = main.item("track.setPan:" + qid(second) + ":knob")->mapToScene({}) - from->mapToScene({});

    main.drag(from, {down, down + QPointF{40, 0}});
    CHECK(trackOf(main, first).pan == Catch::Approx(0.2));
    CHECK(trackOf(main, second).pan == Catch::Approx(0.2));
    main.rig.run("project.undo");
    CHECK(trackOf(main, first).pan == 0.0);
    CHECK(trackOf(main, second).pan == 0.0);
}

TEST_CASE(
    "a crowded mixer scrolls sideways with the wheel, a tilt or Shift, so the last strip and the master are "
    "reachable") {
    MainWindow& main = MainWindow::instance();
    std::string last;
    for (int count = 0; count < 24; ++count) {
        last = main.rig.run("track.addAudio").at("id");
    }
    main.rig.nav.setMixerOpen(true);
    MainWindow::settle();

    QQuickItem* strips = inMixer(main, "mixer.strips");
    const QPointF over = strips->mapToScene({strips->width() / 2, strips->height() / 2});
    REQUIRE(strips->property("contentWidth").toDouble() > strips->width());
    CHECK(inMixer(main, "mixer.scroll")->isVisible());
    CHECK(strips->property("contentX").toDouble() == 0);

    main.wheel(over, {0, -120}, Qt::ShiftModifier);
    const double shifted = strips->property("contentX").toDouble();
    CHECK(shifted > 0);
    main.wheel(over, kWheelRight);
    CHECK(strips->property("contentX").toDouble() > shifted);
    main.wheel(over, -kWheelRight);
    CHECK(strips->property("contentX").toDouble() == shifted);

    main.wheel(over, kWheelRight * 1000);
    const double reach = strips->property("contentWidth").toDouble() - strips->width();
    CHECK(strips->property("contentX").toDouble() == Catch::Approx(reach));
    CHECK(inMixer(main, "mixer.master")->mapToItem(strips, QPointF{0, 0}).x() +
              inMixer(main, "mixer.master")->width() <=
          strips->width() + 1);

    main.rig.nav.setMixerOpen(false);
    MainWindow::settle();
}
