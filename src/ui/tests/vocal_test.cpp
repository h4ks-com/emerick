#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "emerick/app/voices.hpp"
#include "emerick/vocal/guide_singer.hpp"
#include "emerick/vocal/plugin.hpp"
#include "main_window.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

void writeVoice(const std::filesystem::path& folder, const std::string& name) {
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
    std::ofstream(folder / "character.txt") << "name=" << name << "\n";
}

}  // namespace

TEST_CASE("the vocal inspector lists the installed voices, and picking one sets the track's voice") {
    // The window outlives the test, so the plugin it shows does too.
    auto* voices = new std::unique_ptr<Voices>;
    auto* renders = new std::unique_ptr<vocal::Renders>;
    auto* main = new MainWindow([&](ProjectRig& rig) {
        writeVoice(rig.path("voices") / "miku", "Hatsune Miku");
        writeVoice(rig.path("voices") / "teto", "Kasane Teto");
        *voices = std::make_unique<Voices>(rig.registry, rig.path("voices"), QUrl(), std::vector<VocoderDownload>{});
        *renders = vocal::registerWith(
            rig.registry, *rig.controller, rig.nav, **voices, [](const Voice&) { return vocal::guideSinger(); },
            rig.path("vocal"));
    });
    main->voices->rescan();
    const std::string id = main->rig.run("vocal.add").at("track");
    main->rig.nav.setSelectedTrack(QString::fromStdString(id));
    std::vector<Json> picks;
    QObject::connect(&main->rig.registry, &Registry::actionRan,
                     [&](const std::string& action, const Json& params, ActionSource) {
                         if (action == "vocal.setVoice") {
                             picks.push_back(params);
                         }
                     });

    QQuickItem* picker = main->item(QString::fromStdString("vocal.setVoice:" + id));
    CHECK(picker->property("displayText").toString() == "Hatsune Miku");
    REQUIRE(QMetaObject::invokeMethod(picker, "open"));
    for (const char letter : std::string{"teto"}) {
        QTest::keyClick(main->window, letter);
    }
    QTest::keyClick(main->window, Qt::Key_Return);
    CHECK(processUntil(
        [&] { return main->rig.controller->project().track(model::TrackId{id})->data.at("voice") == "teto"; }));
    REQUIRE(picks.size() == 1);
    CHECK(picks[0].at("voice") == "teto");
    CHECK(processUntil([&] { return picker->property("displayText").toString() == "Kasane Teto"; }));
    CHECK(main->item(QString::fromStdString("vocal.render:" + id)) != nullptr);
    MainWindow::settle();
}
