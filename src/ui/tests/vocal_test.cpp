#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <ranges>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/voices.hpp"
#include "emerick/vocal/guide_singer.hpp"
#include "emerick/vocal/plugin.hpp"
#include "main_window.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;

namespace {

constexpr core::Ticks kBeat = 960;

QString qid(const std::string& id) { return QString::fromStdString(id); }

void writeVoice(const std::filesystem::path& folder, const std::string& name) {
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
    std::ofstream(folder / "character.txt") << "name=" << name << "\n";
}

// One window with the vocal plugin for every test here, since QML singletons register once per process.
MainWindow& vocalWindow() {
    // The window outlives the tests, so the plugin it shows does too.
    static auto* voices = new std::unique_ptr<Voices>;
    static auto* renders = new std::unique_ptr<vocal::Renders>;
    static auto* main = new MainWindow([](ProjectRig& rig) {
        writeVoice(rig.path("voices") / "miku", "Hatsune Miku");
        writeVoice(rig.path("voices") / "teto", "Kasane Teto");
        *voices = std::make_unique<Voices>(rig.registry, rig.path("voices"), QUrl(), std::vector<VocoderDownload>{});
        *renders = vocal::registerWith(
            rig.registry, *rig.controller, rig.nav, **voices, [](const Voice&) { return vocal::guideSinger(); },
            rig.path("vocal"));
    });
    return *main;
}

// A vocal clip with notes of a beat each, open in the piano roll.
struct VocalClip {
    MainWindow& main = vocalWindow();
    Json added = main.rig.run("vocal.add");
    std::string clip = added.at("clip");
    std::vector<std::string> notes;

    explicit VocalClip(const std::vector<int>& pitches) {
        Json list = Json::array();
        core::Ticks start = 0;
        for (const int pitch : pitches) {
            list.push_back({{"pitch", pitch}, {"start", start}, {"length", kBeat}, {"lyric", "la"}});
            start += kBeat;
        }
        for (const Json& note : main.rig.run("midi.addNote", {{"clip", clip}, {"notes", list}}).at("notes")) {
            notes.push_back(note.at("id"));
        }
        main.rig.run("midi.editClip", {{"clip", clip}});
        REQUIRE(main.item("pianoRoll.grid")->isVisible());
        MainWindow::settle();
    }

    [[nodiscard]] const model::MidiClip& midi() const {
        return std::get<model::MidiClip>(*main.rig.controller->project().findClip(model::ClipId{clip})->clip);
    }

    [[nodiscard]] std::string lyric(std::size_t index) const {
        return std::ranges::find(midi().notes, model::NoteId{notes.at(index)}, &model::Note::id)->lyric;
    }

    void type(const std::string& text) const {
        for (const char letter : text) {
            QTest::keyClick(main.window, letter);
        }
    }
};

}  // namespace

TEST_CASE("the vocal inspector lists the installed voices, and picking one sets the track's voice") {
    MainWindow& main = vocalWindow();
    main.voices->rescan();
    const std::string id = main.rig.run("vocal.add").at("track");
    main.rig.nav.setSelectedTrack(QString::fromStdString(id));
    std::vector<Json> picks;
    const auto connection = QObject::connect(&main.rig.registry, &Registry::actionRan,
                                             [&](const std::string& action, const Json& params, ActionSource) {
                                                 if (action == "vocal.setVoice") {
                                                     picks.push_back(params);
                                                 }
                                             });

    QQuickItem* picker = main.item(QString::fromStdString("vocal.setVoice:" + id));
    CHECK(picker->property("displayText").toString() == "Hatsune Miku");
    REQUIRE(QMetaObject::invokeMethod(picker, "open"));
    for (const char letter : std::string{"teto"}) {
        QTest::keyClick(main.window, letter);
    }
    QTest::keyClick(main.window, Qt::Key_Return);
    CHECK(processUntil(
        [&] { return main.rig.controller->project().track(model::TrackId{id})->data.at("voice") == "teto"; }));
    REQUIRE(picks.size() == 1);
    CHECK(picks[0].at("voice") == "teto");
    CHECK(processUntil([&] { return picker->property("displayText").toString() == "Kasane Teto"; }));
    CHECK(main.item(QString::fromStdString("vocal.render:" + id)) != nullptr);
    QObject::disconnect(connection);
    MainWindow::settle();
}

TEST_CASE("a vocal clip in the piano roll shows each phrase's sung pitch line and its state band") {
    const VocalClip vocal({60, 62});
    const Json phrase = vocal.main.rig.run("vocal.phrases", {{"track", vocal.added.at("track")}}).at("phrases").at(0);
    const QString start = QString::number(phrase.at("start").get<core::Ticks>());
    CHECK(vocal.main.item("vocal.pitchLine:" + start) != nullptr);
    CHECK(vocal.main.item("vocal.phraseBand") != nullptr);
    CHECK(vocal.main.item("vocal.phrase:" + start) != nullptr);
    CHECK(vocal.main.item("vocal.playPhrase") != nullptr);
    MainWindow::settle();
}

TEST_CASE("dragging over a note with the pitch tool writes the clip's pitch offset as one undo step") {
    const VocalClip vocal({60});
    vocal.main.rig.run("vocal.togglePitchTool");
    CHECK(vocal.main.item("vocal.togglePitchTool")->property("active").toBool());
    QQuickItem* note = vocal.main.item("note:" + qid(vocal.notes[0]));
    const double up = vocal.main.rig.nav.keyHeight() / 2;
    vocal.main.drag(note, {{note->width() / 8, -up}, {note->width() / 4, -up}});
    const model::MidiClip& midi = vocal.midi();
    REQUIRE(midi.data.is_object());
    const Json& points = midi.data.at("pitchOffset");
    CHECK(std::ranges::any_of(points, [](const Json& point) { return point.at("cents").get<double>() > 0.0; }));
    CHECK(vocal.main.rig.controller->project().undoName() == "set pitch offset");
    vocal.main.rig.run("vocal.togglePitchTool");
}

TEST_CASE("the type lyrics field writes the words onto the clip's notes") {
    const VocalClip vocal({60, 62, 64});
    vocal.main.click(vocal.main.item("vocal.setLyrics"));
    QQuickItem* field = vocal.main.item("vocal.setLyrics:text");
    REQUIRE(processUntil([&] { return field->hasActiveFocus(); }));
    vocal.type("hel-lo you");
    QTest::keyClick(vocal.main.window, Qt::Key_Return);
    CHECK(vocal.lyric(0) == "hello");
    CHECK(vocal.lyric(1) == "+");
    CHECK(vocal.lyric(2) == "you");
    CHECK_FALSE(field->isVisible());
}

TEST_CASE("Tab in a vocal note's lyric field moves on to the next note") {
    const VocalClip vocal({60, 62});
    QQuickItem* note = vocal.main.item("note:" + qid(vocal.notes[0]));
    QTest::mouseDClick(vocal.main.window, Qt::LeftButton, Qt::NoModifier,
                       note->mapToScene({2, note->height() / 2}).toPoint());
    QQuickItem* field = vocal.main.item("midi.setLyric");
    REQUIRE(processUntil([&] { return field->hasActiveFocus(); }));
    vocal.type("ka");
    QTest::keyClick(vocal.main.window, Qt::Key_Tab);
    vocal.type("ki");
    QTest::keyClick(vocal.main.window, Qt::Key_Return);
    CHECK(vocal.lyric(0) == "ka");
    CHECK(vocal.lyric(1) == "ki");
}
