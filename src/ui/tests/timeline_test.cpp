#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QTest>
#include <QWheelEvent>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/core_actions.hpp"
#include "emerick/app/qml_exposure.hpp"
#include "emerick/app/wheel.hpp"
#include "emerick/model/clip_edit.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

constexpr int kViewWidth = 1000;
constexpr int kViewHeight = 400;
constexpr QPoint kWheelRight{kWheelFlipsSideways ? 120 : -120, 0};

// QML singletons are registered once per process, so every test shares one view over one project.
struct Timeline {
    ProjectRig rig;
    TrackListModel tracks{*rig.controller, rig.registry};
    PeakCache peaks;
    QQuickView view;

    Timeline() {
        registerCoreActions(rig.registry, rig.nav, {});
        exposeToQml(*view.engine(), rig.registry, rig.nav, *rig.controller, tracks, peaks);
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.loadFromModule("Emerick.Ui", "TrackList");
        REQUIRE(view.status() == QQuickView::Ready);
        view.resize(kViewWidth, kViewHeight);
        view.show();
        REQUIRE(QTest::qWaitForWindowExposed(&view));
    }

    static Timeline& instance() {
        // We never delete the view, because destroying Qt Quick during static teardown crashes.
        static auto* timeline = new Timeline;
        return *timeline;
    }

    // Adds an audio track holding one clip of that many frames at bar 1 and returns the clip id.
    std::string addClip(core::Frames frames = 48000) {
        const std::string track = rig.run("track.addAudio").at("id");
        const std::string name = "ones-" + std::to_string(frames) + ".wav";
        writeConstant(rig.path(name), frames, 1.0F);
        std::string clip = rig.run("clip.import", {{"track", track}, {"path", rig.path(name).string()}}).at("id");
        settle();
        return clip;
    }

    // Lets the views drop the delegates an edit replaced, so a search never finds a stale clip.
    static void settle() {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
    }

    [[nodiscard]] QQuickItem* item(const QString& objectName) const {
        QQuickItem* found = nullptr;
        processUntil([&] {
            found = find(view.rootObject(), objectName);
            return found != nullptr && found->isVisible();
        });
        REQUIRE(found != nullptr);
        return found;
    }

    [[nodiscard]] const model::AudioClip& clip(const std::string& id) const {
        return std::get<model::AudioClip>(*rig.controller->project().findClip(model::ClipId{id})->clip);
    }

    void send(QEvent::Type type, QPointF at, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
        const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event{type, at, view.mapToGlobal(at), button, buttons, modifiers};
        QCoreApplication::sendEvent(&view, &event);
    }

    // Presses at the center of the named item, moves by dx and dy in steps, and releases.
    void drag(const QString& objectName, double dx, Qt::KeyboardModifiers modifiers = Qt::NoModifier, double dy = 0) {
        const QPointF from = press(objectName, modifiers);
        moveBy(from, {dx, dy}, modifiers);
        send(QEvent::MouseButtonRelease, from + QPointF{dx, dy}, Qt::NoButton, modifiers);
        settle();
    }

    QPointF press(const QString& objectName, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QQuickItem* target = item(objectName);
        const QPointF from = target->mapToScene(QPointF{target->width() / 2, target->height() / 2});
        send(QEvent::MouseButtonPress, from, Qt::LeftButton, modifiers);
        return from;
    }

    void moveBy(QPointF from, QPointF by, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        constexpr int kSteps = 5;
        for (int step = 1; step <= kSteps; ++step) {
            send(QEvent::MouseMove, from + by * step / kSteps, Qt::LeftButton, modifiers);
        }
    }

    void wheel(QPoint angle, Qt::KeyboardModifiers modifiers, QPointF at = {kViewWidth / 2.0, kViewHeight / 2.0}) {
        QWheelEvent event{at, view.mapToGlobal(at), {}, angle, Qt::NoButton, modifiers, Qt::NoScrollPhase, false};
        QCoreApplication::sendEvent(&view, &event);
    }

private:
    static QQuickItem* find(QQuickItem* root, const QString& objectName) {
        if (root->objectName() == objectName) {
            return root;
        }
        for (QQuickItem* child : root->childItems()) {
            if (QQuickItem* found = find(child, objectName)) {
                return found;
            }
        }
        return nullptr;
    }
};

}  // namespace

TEST_CASE("dragging a clip selects it and moves it to the nearest beat") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    const auto pixelsPerTick = timeline.rig.nav.pixelsPerTick();

    timeline.drag(QString::fromStdString("clip.move:" + id), 1000 * pixelsPerTick);
    CHECK(timeline.rig.nav.selectedClips() == QStringList{QString::fromStdString(id)});
    CHECK(timeline.clip(id).start == 960);
    CHECK(timeline.rig.controller->project().undoName() == "move clip");

    timeline.drag(QString::fromStdString("clip.move:" + id), 100 * pixelsPerTick, Qt::ControlModifier);
    CHECK(timeline.clip(id).start == 1060);

    timeline.rig.run("edit.toggleSnap");
    timeline.drag(QString::fromStdString("clip.move:" + id), 900 * pixelsPerTick, Qt::ControlModifier);
    CHECK(timeline.clip(id).start == 1920);
    timeline.rig.run("edit.toggleSnap");
}

TEST_CASE("dragging a clip shows where it lands until the drag ends") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    QQuickItem* move = timeline.item(QString::fromStdString("clip.move:" + id));
    const auto tip = [&](const char* property) {
        return QQmlProperty(move->parentItem(), property, qmlContext(move)).read();
    };

    const QPointF from = timeline.press(QString::fromStdString("clip.move:" + id));
    timeline.moveBy(from, {1000 * timeline.rig.nav.pixelsPerTick(), 0});
    const QString landing = "Move clip   " + timeline.rig.controller->ticksText(960, false);
    CHECK(processUntil([&] { return tip("ToolTip.visible").toBool() && tip("ToolTip.text").toString() == landing; }));
    timeline.send(QEvent::MouseButtonRelease, from + QPointF{1000 * timeline.rig.nav.pixelsPerTick(), 0}, Qt::NoButton,
                  Qt::NoModifier);
    CHECK_FALSE(tip("ToolTip.visible").toBool());
    timeline.rig.run("project.undo");
    Timeline::settle();
}

TEST_CASE("a clip's hover handles go away when the pointer leaves the window") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    timeline.rig.run("selection.set", {{"clips", Json::array()}});
    QQuickItem* body = timeline.item(QString::fromStdString("clip.move:" + id));
    QQuickItem* handle = timeline.item(QString::fromStdString("clip.setFade:" + id + ":in"))->parentItem();

    QTest::mouseMove(&timeline.view, body->mapToScene(body->boundingRect().center()).toPoint());
    REQUIRE(processUntil([&] { return handle->isVisible(); }));
    QEvent leave{QEvent::Leave};
    QCoreApplication::sendEvent(&timeline.view, &leave);
    CHECK(processUntil([&] { return !handle->isVisible(); }));
    Timeline::settle();
}

TEST_CASE("dragging a fade handle snaps the fade's edge to the beat grid, and Ctrl places it freely") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    timeline.rig.run("selection.set", {{"clips", {id}}});
    const auto pixelsPerTick = timeline.rig.nav.pixelsPerTick();

    timeline.drag(QString::fromStdString("clip.setFade:" + id + ":in"), 400 * pixelsPerTick, Qt::ControlModifier);
    CHECK(timeline.clip(id).fadeIn == 400);
    CHECK(timeline.rig.controller->project().undoName() == "set clip fades");

    timeline.drag(QString::fromStdString("clip.setFade:" + id + ":out"), -300 * pixelsPerTick, Qt::ControlModifier);
    CHECK(timeline.clip(id).fadeOut == 300);
    CHECK(timeline.clip(id).fadeIn == 400);

    timeline.drag(QString::fromStdString("clip.setFade:" + id + ":in"), 500 * pixelsPerTick);
    CHECK(timeline.clip(id).fadeIn == 960);
}

TEST_CASE("dragging a fade handle up bends the fade's curve and keeps its length, in one undo step") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    timeline.rig.run("clip.setFade", {{"clip", id}, {"fadeOut", 480}});
    timeline.rig.run("selection.set", {{"clips", {id}}});

    timeline.drag(QString::fromStdString("clip.setFade:" + id + ":out"), 2, Qt::NoModifier, -20);
    CHECK(timeline.clip(id).fadeOutCurve > 0.0);
    CHECK(timeline.clip(id).fadeOut == 480);
    CHECK(timeline.rig.controller->project().undoName() == "set clip fades");
    timeline.rig.controller->project().undo();
    CHECK(timeline.clip(id).fadeOutCurve == 0.0);
}

TEST_CASE("a ten minute clip draws only the pixel columns in view at any zoom and scroll") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip(48000 * 600);
    QQuickItem* tracks = timeline.item("tracks");
    const QString name = QString::fromStdString("waveform:" + id);
    const double laneWidth = tracks->property("laneWidth").toDouble();
    const auto columns = [&] { return timeline.item(name)->property("drawnColumns").toInt(); };

    CHECK(timeline.item(name)->width() > 20 * laneWidth);
    CHECK(columns() > 0);
    CHECK(columns() <= laneWidth + 1);
    tracks->setProperty("scrollTicks", 500000);
    CHECK(columns() > 0);
    CHECK(columns() <= laneWidth + 1);
    timeline.rig.nav.setPixelsPerTick(kMaxPixelsPerTick);
    CHECK(columns() <= laneWidth + 1);
    timeline.rig.nav.setPixelsPerTick(kMinPixelsPerTick);
    tracks->setProperty("scrollTicks", 0);
    CHECK(columns() <= laneWidth + 1);
    timeline.rig.nav.setPixelsPerTick(kDefaultPixelsPerTick);
}

TEST_CASE("dragging a clip edge trims it on the beat grid, and with Ctrl off the grid") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();

    timeline.drag(QString::fromStdString("clip.resize:" + id + ":right"), -900 * timeline.rig.nav.pixelsPerTick());
    CHECK(timeline.clip(id).length == 960);
    timeline.drag(QString::fromStdString("clip.resize:" + id + ":right"), -100 * timeline.rig.nav.pixelsPerTick(),
                  Qt::ControlModifier);
    CHECK(timeline.clip(id).length == 860);
}

namespace {

std::string trackOf(const Timeline& timeline, const std::string& clip) {
    return timeline.rig.controller->project().findClip(model::ClipId{clip})->track->id.value;
}

}  // namespace

TEST_CASE("dragging a clip down a row moves it to that audio track in one undo step") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    const std::string from = trackOf(timeline, id);
    const std::string to = timeline.rig.run("track.addAudio").at("id");
    Timeline::settle();

    timeline.drag(QString::fromStdString("clip.move:" + id), 0, Qt::NoModifier, timeline.rig.nav.trackHeight());
    CHECK(trackOf(timeline, id) == to);
    CHECK(timeline.clip(id).start == 0);
    CHECK(timeline.rig.controller->project().undoName() == "move clip");
    timeline.rig.run("project.undo");
    CHECK(trackOf(timeline, id) == from);
    Timeline::settle();
}

TEST_CASE("dragging an audio clip over a MIDI track marks the lane as refused and leaves the clip") {
    Timeline& timeline = Timeline::instance();
    const std::string id = timeline.addClip();
    const std::string from = trackOf(timeline, id);
    const std::string keys = timeline.rig.run("track.addMidi").at("id");
    Timeline::settle();

    const QPointF start = timeline.press(QString::fromStdString("clip.move:" + id));
    const QPointF down{0, static_cast<double>(timeline.rig.nav.trackHeight())};
    timeline.moveBy(start, down);
    QQuickItem* lane = timeline.item(QString::fromStdString("lane.drop:" + keys));
    CHECK(lane->isVisible());
    CHECK_FALSE(lane->property("accepts").toBool());
    timeline.send(QEvent::MouseButtonRelease, start + down, Qt::NoButton, Qt::NoModifier);
    Timeline::settle();
    CHECK(trackOf(timeline, id) == from);
}

TEST_CASE("dragging one of several selected clips moves the whole selection by the same rows and time") {
    Timeline& timeline = Timeline::instance();
    const std::string first = timeline.addClip();
    const std::string from = trackOf(timeline, first);
    const std::string second =
        timeline.rig
            .run("clip.import",
                 {{"track", from}, {"path", timeline.rig.path("ones-48000.wav").string()}, {"at", "3.1.0"}})
            .at("id");
    const std::string to = timeline.rig.run("track.addAudio").at("id");
    timeline.rig.run("selection.set", {{"clips", {first, second}}});
    Timeline::settle();
    const auto pixelsPerTick = timeline.rig.nav.pixelsPerTick();

    timeline.drag(QString::fromStdString("clip.move:" + first), 960 * pixelsPerTick, Qt::NoModifier,
                  timeline.rig.nav.trackHeight());
    CHECK(trackOf(timeline, first) == to);
    CHECK(trackOf(timeline, second) == to);
    CHECK(timeline.clip(first).start == 960);
    CHECK(timeline.clip(second).start == 2 * timeline.rig.controller->ticksPerBar() + 960);
    timeline.rig.run("project.undo");
    CHECK(trackOf(timeline, second) == from);
    Timeline::settle();
}

TEST_CASE("a snapped drag of selected clips off the grid keeps their offsets and never pushes one before bar 1") {
    Timeline& timeline = Timeline::instance();
    const std::vector<std::string> ids{timeline.addClip(), timeline.addClip(), timeline.addClip()};
    for (std::size_t index = 0; index < ids.size(); ++index) {
        timeline.rig.run("clip.move", {{"clip", ids[index]}, {"start", index + 2}});
    }
    timeline.rig.run("selection.set", {{"clips", ids}});
    Timeline::settle();
    const QSignalSpy notices{&timeline.rig.registry, &Registry::noticeRaised};
    const auto bar = timeline.rig.controller->ticksPerBar();
    const QPointF from = timeline.press(QString::fromStdString("clip.move:" + ids[1]));
    const QPointF nudge{200 * timeline.rig.nav.pixelsPerTick(), 0};
    const QPointF barLater{static_cast<double>(bar) * timeline.rig.nav.pixelsPerTick(), 0};

    timeline.moveBy(from, nudge);
    timeline.moveBy(from + nudge, barLater - nudge);
    timeline.send(QEvent::MouseButtonRelease, from + barLater, Qt::NoButton, Qt::NoModifier);
    Timeline::settle();
    CHECK(notices.isEmpty());
    CHECK(timeline.clip(ids[0]).start == bar - 1);
    CHECK(timeline.clip(ids[1]).start == bar);
    CHECK(timeline.clip(ids[2]).start == bar + 1);
    timeline.rig.run("project.undo");
    Timeline::settle();
}

TEST_CASE("dragging an edge of one of several selected clips trims the whole selection in one undo step") {
    Timeline& timeline = Timeline::instance();
    const std::string first = timeline.addClip();
    const std::string track = trackOf(timeline, first);
    const std::string second =
        timeline.rig
            .run("clip.import",
                 {{"track", track}, {"path", timeline.rig.path("ones-48000.wav").string()}, {"at", "3.1.0"}})
            .at("id");
    const std::string other = timeline.rig.run("track.addAudio").at("id");
    const std::string third =
        timeline.rig
            .run("clip.import",
                 {{"track", other}, {"path", timeline.rig.path("ones-48000.wav").string()}, {"at", "1.1.0"}})
            .at("id");
    timeline.rig.run("selection.set", {{"clips", {first, second}}});
    Timeline::settle();
    const auto length = timeline.clip(first).length;
    const auto untouched = timeline.clip(third).length;

    timeline.drag(QString::fromStdString("clip.resize:" + first + ":right"), -960 * timeline.rig.nav.pixelsPerTick());
    CHECK(timeline.clip(first).length == length - 960);
    CHECK(timeline.clip(second).length == length - 960);
    CHECK(timeline.clip(third).length == untouched);
    CHECK(timeline.rig.nav.selectedClips().size() == 2);
    CHECK(timeline.rig.controller->project().undoName() == "resize clip");
    timeline.rig.run("project.undo");
    CHECK(timeline.clip(first).length == length);
    CHECK(timeline.clip(second).length == length);
    Timeline::settle();
}

TEST_CASE("the wheel scrolls sideways with Shift or a horizontal swipe, zooms with Ctrl and sizes tracks with Alt") {
    Timeline& timeline = Timeline::instance();
    Nav& nav = timeline.rig.nav;
    nav.setScrollTicks(0);
    timeline.wheel({0, -120}, Qt::ShiftModifier);
    CHECK(nav.scrollTicks() > 0);
    const double scrolled = nav.scrollTicks();
    timeline.wheel(kWheelRight, Qt::NoModifier);
    CHECK(nav.scrollTicks() > scrolled);

    const double zoom = nav.pixelsPerTick();
    timeline.wheel({0, 120}, Qt::ControlModifier);
    CHECK(nav.pixelsPerTick() > zoom);

    const int height = nav.trackHeight();
    timeline.wheel({0, 120}, Qt::AltModifier);
    CHECK(nav.trackHeight() > height);
    timeline.wheel({0, -240}, Qt::ControlModifier | Qt::AltModifier);
    CHECK(nav.trackHeight() < height);
    CHECK(nav.pixelsPerTick() > zoom);
}

TEST_CASE("a horizontal wheel over a clip scrolls sideways, and with Alt zooms around the pointer") {
    Timeline& timeline = Timeline::instance();
    Nav& nav = timeline.rig.nav;
    const std::string id = timeline.addClip(48000 * 8);
    nav.setScrollTicks(0);
    nav.setPixelsPerTick(kDefaultPixelsPerTick);
    QQuickItem* clip = timeline.item(QString::fromStdString("clip:" + id));
    const QPointF over = clip->mapToScene({clip->width() / 2, clip->height() / 2});

    timeline.wheel(kWheelRight, Qt::NoModifier, over);
    CHECK(nav.scrollTicks() > 0);

    const std::string track = timeline.rig.controller->project().findClip(model::ClipId{id})->track->id.value;
    const double laneLeft = timeline.item(QString::fromStdString("lane:" + track))->mapToScene({0, 0}).x();
    const auto tickUnderPointer = [&] { return nav.scrollTicks() + (over.x() - laneLeft) / nav.pixelsPerTick(); };
    const double zoom = nav.pixelsPerTick();
    const int height = nav.trackHeight();
    const double anchor = tickUnderPointer();
    timeline.wheel({120, 0}, Qt::AltModifier, over);
    CHECK(nav.pixelsPerTick() > zoom);
    CHECK(nav.trackHeight() == height);
    CHECK(std::abs(tickUnderPointer() - anchor) < 1.0);
}

namespace {

const model::Marker& markerOf(const Timeline& timeline, const std::string& id) {
    return *model::findMarker(timeline.rig.controller->project().document(), model::MarkerId{id});
}

}  // namespace

TEST_CASE("double clicking the marker lane adds a marker at the pointer on the beat grid") {
    Timeline& timeline = Timeline::instance();
    Nav& nav = timeline.rig.nav;
    nav.setScrollTicks(0);
    nav.setPixelsPerTick(kDefaultPixelsPerTick);
    const auto before = timeline.rig.controller->project().document().markers.size();
    QQuickItem* lane = timeline.item("marker.add");
    const QPointF at = lane->mapToScene({1000 * nav.pixelsPerTick(), lane->height() / 2});

    QTest::mouseDClick(&timeline.view, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    Timeline::settle();
    REQUIRE(timeline.rig.controller->project().document().markers.size() == before + 1);
    CHECK(markerOf(timeline, nav.selectedMarker().toStdString()).at == 960);
    CHECK(timeline.rig.controller->project().undoName() == "add marker");
}

TEST_CASE("dragging a marker moves it live on the grid as one undo step, and Ctrl places it freely") {
    Timeline& timeline = Timeline::instance();
    Nav& nav = timeline.rig.nav;
    nav.setScrollTicks(0);
    nav.setPixelsPerTick(kDefaultPixelsPerTick);
    const std::string id = timeline.rig.run("marker.add", {{"at", 0}, {"name", "Drag me"}}).at("id");
    const QString flag = QString::fromStdString("marker.move:" + id);
    const QPointF beatStep{1000 * nav.pixelsPerTick(), 0};

    const QPointF start = timeline.press(flag);
    timeline.moveBy(start, beatStep);
    CHECK(processUntil([&] { return markerOf(timeline, id).at == 960; }));
    timeline.moveBy(start + beatStep, beatStep);
    CHECK(processUntil([&] { return markerOf(timeline, id).at == 1920; }));
    timeline.send(QEvent::MouseButtonRelease, start + 2 * beatStep, Qt::NoButton, Qt::NoModifier);
    Timeline::settle();
    CHECK(timeline.rig.controller->project().undoName() == "move marker");
    timeline.rig.run("project.undo");
    CHECK(markerOf(timeline, id).at == 0);
    CHECK(timeline.rig.controller->project().undoName() == "add marker");

    timeline.drag(flag, 1000 * nav.pixelsPerTick(), Qt::ControlModifier);
    CHECK(markerOf(timeline, id).at == 1000);
}

TEST_CASE("dragging a part's end sets its length on the grid as one undo step") {
    Timeline& timeline = Timeline::instance();
    Nav& nav = timeline.rig.nav;
    nav.setScrollTicks(0);
    nav.setPixelsPerTick(kDefaultPixelsPerTick);
    const std::string id = timeline.rig.run("marker.add", {{"at", 0}, {"length", 3840}, {"name", "Loop me"}}).at("id");
    Timeline::settle();

    timeline.drag(QString::fromStdString("marker.setLength:" + id), 1000 * nav.pixelsPerTick());
    CHECK(markerOf(timeline, id).length == 3840 + 960);
    CHECK(markerOf(timeline, id).role == model::PartRole::loop);
    CHECK(timeline.rig.controller->project().undoName() == "set part length");
}

TEST_CASE("a marker flag shortens its name to end at the next marker, and shows it whole when selected") {
    Timeline& timeline = Timeline::instance();
    Nav& nav = timeline.rig.nav;
    constexpr core::Ticks kFar = 400 * 3840;
    nav.setScrollTicks(kFar);
    nav.setPixelsPerTick(kDefaultPixelsPerTick);
    const std::string breakdown = timeline.rig.run("marker.add", {{"at", kFar}, {"name", "Breakdown"}}).at("id");
    const std::string drop = timeline.rig.run("marker.add", {{"at", kFar + 240}, {"name", "Drop"}}).at("id");
    nav.setSelectedMarker({});
    Timeline::settle();

    const auto flag = [&](const std::string& id) { return timeline.item(QString::fromStdString("marker:" + id)); };
    const auto name = [&](const std::string& id) { return timeline.item(QString::fromStdString("marker.name:" + id)); };
    CHECK(flag(breakdown)->width() == Catch::Approx(240 * kDefaultPixelsPerTick));
    CHECK(name(breakdown)->property("truncated").toBool());
    CHECK_FALSE(name(drop)->property("truncated").toBool());

    nav.setSelectedMarker(QString::fromStdString(breakdown));
    Timeline::settle();
    CHECK(flag(breakdown)->width() > 240 * kDefaultPixelsPerTick);
    CHECK_FALSE(name(breakdown)->property("truncated").toBool());
    CHECK(flag(breakdown)->z() > flag(drop)->z());
}

TEST_CASE("dragging over empty lanes selects the clips the band touches, and Shift adds to the selection") {
    Timeline& timeline = Timeline::instance();
    while (!timeline.rig.controller->project().document().tracks.empty()) {
        timeline.rig.run("track.remove",
                         {{"track", timeline.rig.controller->project().document().tracks.front().id.value}});
    }
    timeline.rig.run("transport.locate", {{"at", 0}});
    const std::string first = timeline.addClip();
    const std::string second = timeline.addClip();
    const std::string third = timeline.addClip();
    timeline.rig.run("selection.clear");
    Timeline::settle();

    const double pixelsPerTick = timeline.rig.nav.pixelsPerTick();
    const double rowHeight = timeline.rig.nav.trackHeight();
    const QPointF topLeft =
        timeline.item(QString::fromStdString("lane:" + trackOf(timeline, first)))->mapToScene({0, 0});
    const QPointF from = topLeft + QPointF{3000 * pixelsPerTick, rowHeight / 2};
    const QPointF across{-2000 * pixelsPerTick, rowHeight};
    timeline.send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::NoModifier);
    timeline.moveBy(from, across);
    CHECK(timeline.item("tracks.band")->isVisible());
    timeline.send(QEvent::MouseButtonRelease, from + across, Qt::NoButton, Qt::NoModifier);
    CHECK(timeline.rig.nav.selectedClips() ==
          QStringList{QString::fromStdString(first), QString::fromStdString(second)});

    const QPointF below = from + QPointF{0, 2 * rowHeight};
    const QPointF left{-2000 * pixelsPerTick, 0};
    timeline.send(QEvent::MouseButtonPress, below, Qt::LeftButton, Qt::ShiftModifier);
    timeline.moveBy(below, left, Qt::ShiftModifier);
    timeline.send(QEvent::MouseButtonRelease, below + left, Qt::NoButton, Qt::ShiftModifier);
    CHECK(timeline.rig.nav.selectedClips().size() == 3);
    CHECK(timeline.rig.nav.selectedClips().contains(QString::fromStdString(third)));
}

TEST_CASE("dragging a MIDI clip's loop handle repeats its content live in one undo step, and the lower edge resizes") {
    Timeline& timeline = Timeline::instance();
    while (!timeline.rig.controller->project().document().tracks.empty()) {
        timeline.rig.run("track.remove",
                         {{"track", timeline.rig.controller->project().document().tracks.front().id.value}});
    }
    const std::string track = timeline.rig.run("track.addMidi").at("id");
    const std::string id = timeline.rig.run("midi.addClip", {{"track", track}, {"at", 0}}).at("id");
    timeline.rig.run("midi.addNote", {{"clip", id}, {"pitch", 60}, {"start", 0}});
    timeline.rig.nav.setScrollTicks(0);
    Timeline::settle();
    const auto midi = [&] {
        return std::get<model::MidiClip>(*timeline.rig.controller->project().findClip(model::ClipId{id})->clip);
    };
    const QString handle = QString::fromStdString("clip.setLoopLength:" + id);
    const double pixelsPerTick = timeline.rig.nav.pixelsPerTick();

    const QPointF from = timeline.press(handle);
    timeline.moveBy(from, {4000 * pixelsPerTick, 0});
    CHECK(processUntil([&] { return midi().loopLength == 7680; }));
    timeline.moveBy(from + QPointF{4000 * pixelsPerTick, 0}, {1900 * pixelsPerTick, 0});
    CHECK(processUntil([&] { return midi().loopLength == 9600; }));
    timeline.send(QEvent::MouseButtonRelease, from + QPointF{5900 * pixelsPerTick, 0}, Qt::NoButton, Qt::NoModifier);
    Timeline::settle();
    CHECK(midi().length == 3840);
    CHECK(timeline.rig.controller->project().undoName() == "set loop length");
    CHECK(timeline.item(QString::fromStdString("clip.repeat:" + id + ":2"))->width() ==
          Catch::Approx(1920 * pixelsPerTick));

    timeline.drag(QString::fromStdString("clip.resize:" + id + ":right"), -1900 * pixelsPerTick);
    CHECK(midi().length == 1920);
    CHECK(midi().loopLength == 9600);

    for (const QString& grip : {handle, QString::fromStdString("clip.resize:" + id + ":right")}) {
        QQuickItem* target = timeline.item(grip);
        timeline.send(QEvent::MouseMove, target->mapToScene({target->width() / 2, target->height() / 2}), Qt::NoButton,
                      Qt::NoModifier);
        CHECK(timeline.view.cursor().shape() == Qt::SizeHorCursor);
    }

    timeline.rig.run("project.undo");
    timeline.rig.run("project.undo");
    CHECK(midi().loopLength == 0);
    Timeline::settle();
}

TEST_CASE("dropping files on a lane imports them at the pointer onto that track and new ones, as one undo step") {
    Timeline& timeline = Timeline::instance();
    ProjectRig& rig = timeline.rig;
    while (!rig.controller->project().document().tracks.empty()) {
        rig.run("track.remove", {{"track", rig.controller->project().document().tracks.front().id.value}});
    }
    const std::string keys = rig.run("track.addMidi", {{"name", "Keys"}}).at("id");
    const std::string notes = rig.run("midi.addClip", {{"track", keys}, {"at", 0}}).at("id");
    rig.run("midi.addNote", {{"clip", notes}, {"pitch", 60}, {"start", 0}});
    rig.run("export.midi", {{"path", rig.path("song.mid").string()}});
    rig.run("track.remove", {{"track", keys}});
    const std::string vox = rig.run("track.addAudio", {{"name", "Vox"}}).at("id");
    writeConstant(rig.path("take.wav"), 48000, 0.5F);
    rig.nav.setScrollTicks(0);
    Timeline::settle();
    QQuickItem* lane = timeline.item(QString::fromStdString("lane:" + vox));
    const double pixelsPerTick = rig.nav.pixelsPerTick();
    const QPointF at = lane->mapToScene({1000 * pixelsPerTick, lane->height() / 2});
    QMimeData files;
    files.setUrls({QUrl::fromLocalFile(QString::fromStdString(rig.path("take.wav").string())),
                   QUrl::fromLocalFile(QString::fromStdString(rig.path("song.mid").string()))});

#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    const QPointF dragAt = at;
#else
    // Qt 6.11, which the Docker image builds with, has only the QPoint drag event constructors.
    const QPoint dragAt = at.toPoint();
#endif
    QDragEnterEvent enter{dragAt, Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier};
    QCoreApplication::sendEvent(&timeline.view, &enter);
    QDragMoveEvent move{dragAt, Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier};
    QCoreApplication::sendEvent(&timeline.view, &move);
    CHECK(timeline.item("tracks.fileDropTarget")->isVisible());
    QDropEvent drop{at, Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier};
    QCoreApplication::sendEvent(&timeline.view, &drop);
    Timeline::settle();

    const auto& tracks = rig.controller->project().document().tracks;
    REQUIRE(tracks.size() == 2);
    REQUIRE(tracks[0].clips.size() == 1);
    CHECK(model::clipStart(tracks[0].clips[0]) == 960);
    CHECK(tracks[1].name == "Keys");
    REQUIRE(tracks[1].clips.size() == 1);
    CHECK(model::clipStart(tracks[1].clips[0]) == 960);
    CHECK(rig.controller->project().undoName() == "import files");
    rig.run("project.undo");
    CHECK(rig.controller->project().document().tracks.size() == 1);
    // The list deletes the removed track's row after a frame, and that delete must run before the app exits.
    QTest::qWait(100);
    Timeline::settle();
}
