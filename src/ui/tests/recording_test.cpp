#include <QColor>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "emerick/model/clip_edit.hpp"
#include "main_window.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

QString qid(const std::string& id) { return QString::fromStdString(id); }

const model::Track& trackOf(const MainWindow& main, const std::string& id) {
    return *main.rig.controller->project().track(model::TrackId{id});
}

// Finds hidden items too, which MainWindow::find skips.
QQuickItem* findHidden(QQuickItem* root, const QString& objectName) {
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findHidden(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("an armed track's take grows on its lane while recording, notes and waveform included, and lands on stop") {
    MainWindow& main = MainWindow::instance();
    const std::string keys = main.rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    const std::string vox = main.rig.run("track.addAudio", {{"name", "Vox"}}).at("id");
    main.rig.run("track.armAll", {{"value", true}});
    main.rig.run("transport.record");
    main.rig.audio->setInput("interface", 1, std::vector<float>(96000, 0.5F));
    main.rig.midi->inject(kMidiPort, std::vector<std::uint8_t>{0x90, 60, 100},
                          main.rig.audio->hostTimeAt(main.rig.audio->processedFrames()));

    QQuickItem* midiTake = main.item("takePreview:" + qid(keys));
    QQuickItem* audioTake = main.item("takePreview:" + qid(vox));
    REQUIRE(processUntil([&] {
        QQuickItem* notes = MainWindow::find(midiTake, "takeNotes");
        return notes != nullptr && notes->property("notes").toList().size() == 1;
    }));
    const double width = midiTake->width();
    REQUIRE(processUntil([&] { return midiTake->width() > width && audioTake->width() > 1.0; }));
    QQuickItem* waveform = MainWindow::find(audioTake, "takeWaveform");
    REQUIRE(waveform != nullptr);
    CHECK(waveform->property("frames").toLongLong() > 0);
    CHECK(midiTake->property("title").toString() == "Keys");
    CHECK(trackOf(main, keys).clips.empty());
    CHECK(trackOf(main, vox).clips.empty());

    main.rig.run("transport.stop");
    REQUIRE(processUntil([&] { return !trackOf(main, keys).clips.empty() && !trackOf(main, vox).clips.empty(); }));
    REQUIRE(processUntil([&] { return !midiTake->isVisible() && !audioTake->isVisible(); }));
    main.rig.run("track.armAll", {{"value", false}});
    MainWindow::settle();
}

TEST_CASE("the Inspector's record delay field sets the selected track's delay in milliseconds") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    const QString field = "track.setRecordDelay:" + qid(vox);
    MainWindow::settle();

    main.drag(main.item(field), {40, 0});
    CHECK(trackOf(main, vox).recordDelayMs == Catch::Approx(10.0));
    CHECK(main.rig.controller->project().undoName() == "set track record delay");
    main.rig.run("track.setRecordDelay", {{"track", vox}, {"ms", -7.5}});
    MainWindow::settle();
    CHECK(main.item(field)->property("value").toDouble() == Catch::Approx(-7.5));
    CHECK(main.item(field)->property("displayText").toString() == "-7.5 ms");
}

TEST_CASE("a muted clip greys out with a muted icon, and unmuting brings back its color") {
    MainWindow& main = MainWindow::instance();
    const std::string vox = main.rig.run("track.addAudio").at("id");
    writeConstant(main.rig.path("ones.wav"), 48000, 1.0F);
    const std::string clip =
        main.rig.run("clip.import", {{"track", vox}, {"path", main.rig.path("ones.wav").string()}}).at("id");
    main.rig.run("selection.set", {{"clips", {clip}}});
    MainWindow::settle();
    QQuickItem* icon = findHidden(main.item("clip:" + qid(clip)), "clip.muted:" + qid(clip));
    REQUIRE(icon != nullptr);
    QQuickItem* body = icon->parentItem()->parentItem();
    const QColor color = body->property("color").value<QColor>();
    CHECK_FALSE(icon->isVisible());

    QTest::keyClick(main.window, Qt::Key_M, Qt::MetaModifier);
    REQUIRE(processUntil([&] { return icon->isVisible(); }));
    CHECK(body->property("color").value<QColor>() != color);
    CHECK(main.rig.controller->project().undoName() == "mute clip");

    main.rig.run("project.undo");
    REQUIRE(processUntil([&] { return !icon->isVisible(); }));
    CHECK(body->property("color").value<QColor>() == color);
    main.rig.run("selection.clear");
    MainWindow::settle();
}

TEST_CASE("a clip with takes shows how many there are, and its menu plays another take") {
    MainWindow& main = MainWindow::instance();
    const std::string keys = main.rig.run("track.addMidi", {{"name", "Pad"}}).at("id");
    const model::TakeGroupId group{"take-group"};
    std::vector<model::ClipId> clips;
    main.rig.controller->project().editTrack(model::TrackId{keys}, "add takes", [&](model::Track& track) {
        for (const bool muted : {true, false}) {
            model::MidiClip clip;
            clip.length = 1920;
            clip.muted = muted;
            clip.takeGroup = group;
            clips.push_back(clip.id);
            track.clips.emplace_back(std::move(clip));
        }
    });
    MainWindow::settle();

    QQuickItem* badge = main.item("take.setActive:" + qid(clips[1].value));
    QObject* menu = badge->findChild<QObject*>("take.setActive:" + qid(clips[1].value) + ":menu");
    REQUIRE(menu != nullptr);
    QQuickItem* first = nullptr;
    QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, first), Q_ARG(int, 0));
    REQUIRE(first != nullptr);
    CHECK(first->objectName() == "take.setActive:" + qid(clips[1].value) + ":" + qid(clips[0].value));
    CHECK_FALSE(first->property("marked").toBool());

    QMetaObject::invokeMethod(first->property("action").value<QObject*>(), "trigger");
    MainWindow::settle();
    const model::Track& track = trackOf(main, keys);
    CHECK(model::activeTake(track, group) == &track.clips.front());
    CHECK(main.rig.controller->project().undoName() == "play take");
    CHECK(main.item("clip:" + qid(clips[0].value))->z() > main.item("clip:" + qid(clips[1].value))->z());
    main.rig.run("project.undo");
    MainWindow::settle();
}

TEST_CASE("only a take of a group shows a take title, and the inspector names a kept take as its clip does") {
    MainWindow& main = MainWindow::instance();
    const std::string lead = main.rig.run("track.addMidi", {{"name", "Lead"}}).at("id");
    const std::string plain = main.rig.run("midi.addClip", {{"track", lead}, {"at", 7680}, {"length", 1920}}).at("id");
    const model::TakeGroupId group{"kept-group"};
    std::vector<model::ClipId> clips;
    main.rig.controller->project().editTrack(model::TrackId{lead}, "add takes", [&](model::Track& track) {
        for (const bool muted : {true, false}) {
            model::MidiClip clip;
            clip.length = 1920;
            clip.muted = muted;
            clip.takeGroup = group;
            clips.push_back(clip.id);
            track.clips.emplace_back(std::move(clip));
        }
    });
    MainWindow::settle();
    CHECK(main.item("clip.name:" + qid(plain))->property("text").toString() == "Lead");
    CHECK(main.item("clip.name:" + qid(clips[1].value))->property("text").toString() == "Take 3");

    main.rig.run("selection.set", {{"clips", {clips[1].value}}});
    main.rig.run("take.keep", {{"group", group.value}, {"take", clips[1].value}});
    MainWindow::settle();
    CHECK(main.item("clip.name:" + qid(clips[1].value))->property("text").toString() == "Take 3");
    CHECK(main.item("inspector.clipTitle")->property("text").toString() == "Lead   Take 3");

    const std::string riff = main.rig.run("track.addMidi", {{"name", "Riff"}}).at("id");
    model::ClipId named;
    main.rig.controller->project().editTrack(model::TrackId{riff}, "add takes", [&](model::Track& track) {
        for (const bool muted : {true, false}) {
            model::MidiClip clip;
            clip.length = 1920;
            clip.muted = muted;
            clip.name = muted ? "" : "Riff";
            clip.takeGroup = model::TakeGroupId{"named-group"};
            named = clip.id;
            track.clips.emplace_back(std::move(clip));
        }
    });
    main.rig.run("selection.set", {{"clips", {named.value}}});
    MainWindow::settle();
    CHECK(main.item("inspector.clipTitle")->property("text").toString() == "Riff");
    main.rig.run("selection.clear");
    MainWindow::settle();
}

TEST_CASE("the takes badge of stacked takes opens one menu, and picking a take closes it") {
    MainWindow& main = MainWindow::instance();
    const std::string pad = main.rig.run("track.addMidi", {{"name", "Pad"}}).at("id");
    std::vector<model::ClipId> clips;
    main.rig.controller->project().editTrack(model::TrackId{pad}, "add takes", [&](model::Track& track) {
        for (const bool muted : {true, false}) {
            model::MidiClip clip;
            clip.length = 1920;
            clip.muted = muted;
            clip.takeGroup = model::TakeGroupId{"picked-group"};
            clips.push_back(clip.id);
            track.clips.emplace_back(std::move(clip));
        }
    });
    MainWindow::settle();
    const auto menuOf = [&](const model::ClipId& clip) {
        const QString badge = "take.setActive:" + qid(clip.value);
        return findHidden(main.window->contentItem(), badge)->findChild<QObject*>(badge + ":menu");
    };
    QObject* menu = menuOf(clips[1]);
    QObject* hidden = menuOf(clips[0]);
    REQUIRE(menu != nullptr);
    REQUIRE(hidden != nullptr);

    main.drag(main.item("take.setActive:" + qid(clips[1].value)),
              QPointF{main.item("clip:" + qid(clips[1].value))->width(), 0});
    CHECK(model::clipStart(*main.rig.controller->project().findClip(clips[1])->clip) > 0);
    main.rig.run("project.undo");
    MainWindow::settle();

    main.click(main.item("take.setActive:" + qid(clips[1].value)));
    REQUIRE(processUntil([&] { return menu->property("opened").toBool(); }));
    CHECK_FALSE(hidden->property("visible").toBool());

    QQuickItem* first = nullptr;
    QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, first), Q_ARG(int, 0));
    REQUIRE(first != nullptr);
    main.click(first);

    CHECK(processUntil([&] { return !menu->property("visible").toBool(); }));
    CHECK_FALSE(hidden->property("visible").toBool());
    CHECK(main.rig.controller->project().undoName() == "play take");
    main.rig.run("project.undo");
    MainWindow::settle();

    main.rig.nav.setPianoRollOpen(false);
    QQuickItem* badge = main.item("take.setActive:" + qid(clips[1].value));
    QTest::mouseDClick(main.window, Qt::LeftButton, Qt::NoModifier,
                       badge->mapToScene({badge->width() / 2, badge->height() / 2}).toPoint());
    CHECK(processUntil([&] { return main.rig.nav.pianoRollOpen(); }));
    MainWindow::settle();
    CHECK_FALSE(menu->property("visible").toBool());
    main.rig.nav.setPianoRollOpen(false);
    MainWindow::settle();
}

TEST_CASE("the recording preview over a take group shows the title of the take it becomes") {
    MainWindow& main = MainWindow::instance();
    const std::string lead = main.rig.run("track.addMidi", {{"name", "Group"}}).at("id");
    main.rig.controller->project().editTrack(model::TrackId{lead}, "add takes", [&](model::Track& track) {
        for (const bool muted : {true, false}) {
            model::MidiClip clip;
            clip.length = 3840;
            clip.muted = muted;
            clip.takeGroup = model::TakeGroupId{"preview-group"};
            track.clips.emplace_back(std::move(clip));
        }
    });
    main.rig.run("transport.locate", {{"at", 0}});
    main.rig.run("track.setArm", {{"track", lead}, {"value", true}});
    main.rig.run("transport.record");
    main.rig.midi->inject(kMidiPort, std::vector<std::uint8_t>{0x90, 60, 100},
                          main.rig.audio->hostTimeAt(main.rig.audio->processedFrames()));

    QQuickItem* preview = main.item("takePreview:" + qid(lead));
    CHECK(processUntil([&] { return preview->property("title").toString() == "Take 3"; }));
    REQUIRE(processUntil([&] {
        QQuickItem* notes = MainWindow::find(preview, "takeNotes");
        return notes != nullptr && notes->property("notes").toList().size() == 1;
    }));
    main.rig.run("transport.stop");
    REQUIRE(processUntil([&] { return trackOf(main, lead).clips.size() == 3; }));
    main.rig.run("track.setArm", {{"track", lead}, {"value", false}});
    MainWindow::settle();
}

TEST_CASE("the playing take draws under the recording preview and under every clip of a drag") {
    MainWindow& main = MainWindow::instance();
    const std::string keys = main.rig.run("track.addMidi", {{"name", "Pad"}}).at("id");
    model::ClipId playing;
    main.rig.controller->project().editTrack(model::TrackId{keys}, "add takes", [&](model::Track& track) {
        for (const bool muted : {true, false}) {
            model::MidiClip clip;
            clip.length = 3840;
            clip.muted = muted;
            clip.takeGroup = model::TakeGroupId{"group"};
            playing = clip.id;
            track.clips.emplace_back(std::move(clip));
        }
    });
    const std::string lead = main.rig.run("midi.addClip", {{"track", keys}, {"at", 7680}, {"length", 1920}}).at("id");
    const std::string follower =
        main.rig.run("midi.addClip", {{"track", keys}, {"at", 1920}, {"length", 1920}}).at("id");
    main.rig.run("selection.set", {{"clips", {lead, follower}}});
    MainWindow::settle();
    const double playingZ = main.item("clip:" + qid(playing.value))->z();
    CHECK(findHidden(main.window->contentItem(), "takePreview:" + qid(keys))->z() > playingZ);

    QQuickItem* move = main.item("clip.move:" + qid(lead));
    const QPointF press = move->mapToScene({move->width() / 2, move->height() / 2});
    main.send(QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::NoModifier);
    for (int step = 1; step <= 5; ++step) {
        main.send(QEvent::MouseMove, press + QPointF{4.0 * step, 0}, Qt::LeftButton, Qt::NoModifier);
    }
    CHECK(main.item("clip:" + qid(follower))->z() > playingZ);
    main.send(QEvent::MouseButtonRelease, press + QPointF{20, 0}, Qt::NoButton, Qt::NoModifier);
    MainWindow::settle();
    CHECK(main.item("clip:" + qid(follower))->z() <= playingZ);
    main.rig.run("selection.clear");
    MainWindow::settle();
}
