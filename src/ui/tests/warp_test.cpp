#include <QStringList>
#include <QVariantList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <numbers>
#include <string>
#include <variant>
#include <vector>

#include "main_window.hpp"

using Catch::Approx;
using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

QString qid(const std::string& id) { return QString::fromStdString(id); }

struct Take {
    std::string track;
    std::string clip;
};

// Adds an audio track playing decaying 440 Hz plucks that start at each of the seconds, from bar 1.
Take addTake(MainWindow& main, const std::vector<double>& starts) {
    constexpr double kSeconds = 2.5;
    std::vector<float> samples(static_cast<std::size_t>(kSeconds * kRate), 0.0F);
    for (const double start : starts) {
        for (auto frame = static_cast<std::size_t>(start * kRate); frame < samples.size(); ++frame) {
            const double t = (static_cast<double>(frame) / kRate) - start;
            samples[frame] +=
                static_cast<float>(0.5 * std::exp(-t * 12.0) * std::sin(2 * std::numbers::pi * 440.0 * t));
        }
    }
    const std::string track = main.rig.run("track.addAudio").at("id");
    const std::string name = "take-" + track + ".wav";
    writeWav(main.rig.path(name), {samples}, kRate);
    const std::string clip =
        main.rig.run("clip.import", {{"track", track}, {"path", main.rig.path(name).string()}, {"at", 0}}).at("id");
    MainWindow::settle();
    return {.track = track, .clip = clip};
}

const model::AudioClip& audioClip(const MainWindow& main, const std::string& id) {
    return std::get<model::AudioClip>(*main.rig.controller->project().findClip(model::ClipId{id})->clip);
}

QStringList onsetIds(MainWindow& main, const std::string& clip) {
    QVariantList onsets;
    processUntil([&] {
        onsets = main.rig.controller->clipOnsets(qid(clip), {});
        return !onsets.isEmpty();
    });
    QStringList ids;
    for (const QVariant& onset : onsets) {
        ids.append(onset.toMap().value("id").toString());
    }
    return ids;
}

}  // namespace

TEST_CASE("the warp view button shows a track's onsets and its stretch mode, and a click on an onset adds a marker") {
    MainWindow& main = MainWindow::instance();
    const Take take = addTake(main, {0.52, 0.99, 1.5});
    const QStringList onsets = onsetIds(main, take.clip);
    REQUIRE(onsets.size() == 3);

    main.click(main.item("track.toggleWarpView:" + qid(take.track)));
    CHECK(main.rig.nav.warpTracks().contains(qid(take.track)));
    CHECK(main.item("clip.setStretchMode:" + qid(take.track))->property("text").toString() == "Automatic");

    main.click(main.item("clip.setWarpMarkers:" + qid(take.clip) + ":" + onsets.at(1)));
    REQUIRE(audioClip(main, take.clip).warp.size() == 1);
    CHECK(audioClip(main, take.clip).warp.front().srcSec == Approx(0.99).margin(0.003));
    CHECK(main.item("clip.setWarpMarkers:" + qid(take.clip) + ":marker:0")->isVisible());

    main.click(main.item("track.toggleWarpView:" + qid(take.track)));
    CHECK_FALSE(main.rig.nav.warpTracks().contains(qid(take.track)));
    MainWindow::settle();
}

TEST_CASE("a track header in warp view fits its name, buttons and stretch mode picker side by side") {
    const int trackHeight = GENERATE(kDefaultTrackHeight, 40);
    MainWindow& main = MainWindow::instance();
    const Take take = addTake(main, {0.5});
    main.rig.registry.setSetting("view.headerWidth", 240);
    main.rig.nav.setTrackHeight(trackHeight);
    main.rig.run("track.toggleWarpView", {{"track", take.track}});
    MainWindow::settle();

    QQuickItem* header = main.item("track.name:" + qid(take.track));
    MainWindow::scrollIntoView(header);
    main.hover(header);
    MainWindow::settle();
    while (!header->property("warpView").isValid()) {
        header = header->parentItem();
    }
    REQUIRE(header->width() == 240);
    REQUIRE(header->height() == trackHeight);
    std::vector<QRectF> boxes;
    for (const char* name : {"track.select", "track.name", "clip.setStretchMode", "track.toggleWarpView",
                             "track.showMenu", "track.setMute", "track.setSolo", "track.setArm", "track.setMonitor"}) {
        CAPTURE(name, trackHeight);
        QQuickItem* item = MainWindow::find(header, QString{name} + ":" + qid(take.track));
        if (QString{name} == "track.showMenu" && trackHeight < kDefaultTrackHeight) {
            CHECK(item == nullptr);
            continue;
        }
        REQUIRE(item != nullptr);
        const QRectF box = item->mapRectToItem(header, QRectF{0, 0, item->width(), item->height()});
        CHECK(box.left() >= 0);
        CHECK(box.right() <= header->width());
        CHECK(box.top() >= 0);
        CHECK(box.bottom() <= header->height());
        for (const QRectF& other : boxes) {
            CHECK_FALSE(box.intersects(other));
        }
        boxes.push_back(box);
    }
    CHECK(boxes.at(1).width() >= (trackHeight < kDefaultTrackHeight ? 20 : 30));
    CHECK(boxes.at(2).width() >= 30);

    // The window outlives the test, so we wait for the onset analysis here before the process can exit under it.
    CHECK_FALSE(onsetIds(main, take.clip).isEmpty());
    main.rig.run("track.toggleWarpView", {{"track", take.track}});
    main.rig.nav.setTrackHeight(kDefaultTrackHeight);
}

TEST_CASE("dragging a warp marker stretches its neighbors in one undo step, and Alt-drag slides the audio under it") {
    MainWindow& main = MainWindow::instance();
    const Take take = addTake(main, {0.5, 1.0, 1.5});
    main.rig.run("clip.setWarpMarkers",
                 {{"clip", take.clip},
                  {"markers", Json::array({Json{{"srcSec", 0.5}, {"tick", 960}}, Json{{"srcSec", 1.0}, {"tick", 1920}},
                                           Json{{"srcSec", 1.5}, {"tick", 2880}}})}});
    main.rig.run("track.toggleWarpView", {{"track", take.track}});
    const double pixelsPerTick = main.rig.nav.pixelsPerTick();
    QQuickItem* middle = main.item("clip.setWarpMarkers:" + qid(take.clip) + ":marker:1");
    MainWindow::scrollIntoView(middle);

    main.drag(middle, QPointF{240 * pixelsPerTick, 0}, Qt::ControlModifier);
    CHECK(audioClip(main, take.clip).warp.at(1).tick == Approx(2160).margin(2));
    CHECK(audioClip(main, take.clip).warp.at(1).srcSec == Approx(1.0));
    CHECK(main.rig.controller->project().undoName() == "set warp markers");
    CHECK(main.item("clip.warpTint:" + qid(take.clip) + ":1")->isVisible());

    main.rig.controller->project().undo();
    CHECK(audioClip(main, take.clip).warp.at(1).tick == 1920);

    main.drag(main.item("clip.setWarpMarkers:" + qid(take.clip) + ":marker:1"), QPointF{240 * pixelsPerTick, 0},
              Qt::AltModifier);
    CHECK(audioClip(main, take.clip).warp.at(1).tick == 1920);
    CHECK(audioClip(main, take.clip).warp.at(1).srcSec == Approx(0.875).margin(0.005));
}

TEST_CASE("Q quantizes the selected audio clips through their onsets") {
    MainWindow& main = MainWindow::instance();
    const Take take = addTake(main, {0.52, 0.99, 1.5});
    main.rig.run("selection.set", {{"clips", {take.clip}}});
    QTest::keyClick(main.window, Qt::Key_Q);
    REQUIRE(processUntil([&] { return !audioClip(main, take.clip).warp.empty(); }));
    CHECK(audioClip(main, take.clip).warp.size() == 3);
    CHECK(main.rig.controller->project().undoName() == "quantize audio");
}
