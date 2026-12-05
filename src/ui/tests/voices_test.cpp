#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "main_window.hpp"

using namespace emerick::app;
using namespace emerick::app::test;

TEST_CASE(
    "the voices tab lists installed voices, keeps open terms and a pending remove while the list changes, and "
    "Remove deletes one on a second click") {
    MainWindow& main = MainWindow::instance();
    const std::filesystem::path teto = main.rig.path("voices") / "teto";
    std::filesystem::create_directories(teto);
    std::ofstream(teto / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
    std::ofstream(teto / "readme.txt") << "Free for covers.";
    main.rig.run("voice.open");
    CHECK(main.item("voice.import") != nullptr);
    CHECK(main.item("settings.show.voices") != nullptr);

    QQuickItem* terms = main.item("voice.terms:teto");
    main.click(terms);
    CHECK(main.item("voice.row:teto")->property("terms").toString() == "Free for covers.");
    CHECK(terms->property("text").toString() == "Hide terms");

    main.click(main.item("voice.remove:teto"));
    main.rig.registry.setSetting("view.stripWidth", 90);
    MainWindow::settle();
    CHECK(main.item("voice.row:teto")->property("terms").toString() == "Free for covers.");
    QQuickItem* remove = main.item("voice.remove:teto");
    CHECK(std::filesystem::exists(teto));
    CHECK(remove->property("text").toString() == "Confirm remove");
    main.click(remove);
    CHECK(processUntil([&] { return !std::filesystem::exists(teto); }));

    main.click(MainWindow::find(main.item("library.list"), "library.open"));
    CHECK_FALSE(main.rig.nav.voicesShown());
    CHECK(main.item("library.install:salamander-grand-piano") != nullptr);
    MainWindow::settle();
    main.rig.nav.setLibrariesOpen(false);
    MainWindow::settle();
}
