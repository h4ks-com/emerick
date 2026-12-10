#include "emerick/app/voices.hpp"

#include <miniz.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QUrl>
#include <QtEnvironmentVariables>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/nav.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/app/zip_archive.hpp"
#include "qt_app.hpp"

using namespace emerick::app;
using Catch::Matchers::ContainsSubstring;

namespace {

using Entries = std::vector<std::pair<std::string, std::string>>;

// Shift_JIS for テト, which is not valid UTF-8.
const std::string kTetoShiftJis = "\x83\x65\x83\x67";

std::vector<std::string> entries(const std::filesystem::path& folder) {
    std::vector<std::string> names;
    if (std::filesystem::exists(folder)) {
        for (const auto& entry : std::filesystem::directory_iterator(folder)) {
            names.push_back(entry.path().filename().string());
        }
    }
    return names;
}

void writeFiles(const std::filesystem::path& folder, const Entries& files) {
    for (const auto& [name, text] : files) {
        std::filesystem::create_directories((folder / name).parent_path());
        std::ofstream(folder / name, std::ios::binary) << text;
    }
}

// Entry names are bytes; names marked as UTF-8 set the zip's UTF-8 flag, as zip tools from Japan leave it unset.
void writeZip(const std::filesystem::path& file, const Entries& files, bool utf8Names = true) {
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_file(&zip, file.string().c_str(), 0) == MZ_TRUE);
    const mz_uint flags = MZ_DEFAULT_LEVEL | (utf8Names ? 0U : static_cast<mz_uint>(MZ_ZIP_FLAG_ASCII_FILENAME));
    for (const auto& [name, text] : files) {
        REQUIRE(mz_zip_writer_add_mem(&zip, name.c_str(), text.data(), text.size(), flags) == MZ_TRUE);
    }
    REQUIRE(mz_zip_writer_finalize_archive(&zip) == MZ_TRUE);
    REQUIRE(mz_zip_writer_end(&zip) == MZ_TRUE);
}

const Entries kTeto = {{"Teto/character.txt", "name=Kasane Teto\r\nauthor=Twindrill\r\nimage=teto.bmp\r\n"},
                       {"Teto/readme.txt", "Free for non-commercial use."},
                       {"Teto/A4/oto.ini", "a.wav=a,0,0,0,0,0\r\n"},
                       {"Teto/C5/oto.ini", "a.wav=a,0,0,0,0,0\r\n"}};

std::string sha256Of(const std::filesystem::path& file) {
    QFile read(QString::fromStdString(file.string()));
    REQUIRE(read.open(QIODevice::ReadOnly));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&read);
    return hash.result().toHex().toStdString();
}

std::string fileUrl(const std::filesystem::path& file) {
    return QUrl::fromLocalFile(QString::fromStdString(file.string())).toString().toStdString();
}

struct VoiceRig {
    explicit VoiceRig(std::vector<VocoderDownload> vocoders = {}) {
        ensureApplication();
        voices = registerVoices(registry, nav, folder(), QUrl::fromLocalFile(EMERICK_VOICE_INDEX), std::move(vocoders));
    }

    [[nodiscard]] std::filesystem::path path(const std::string& name) const {
        return std::filesystem::path{dir.path().toStdString()} / name;
    }
    [[nodiscard]] std::filesystem::path folder() const { return path("voices"); }
    [[nodiscard]] std::filesystem::path zip(const std::string& name, const Entries& files,
                                            bool utf8Names = true) const {
        writeZip(path(name), files, utf8Names);
        return path(name);
    }
    Json import(const std::filesystem::path& source, bool replace = false) {
        return registry.run("voice.import", {{"path", source.string()}, {"replace", replace}});
    }

    QTemporaryDir dir;
    Registry registry{dir.filePath("settings.ini")};
    Nav nav;
    std::unique_ptr<Voices> voices;
};

}  // namespace

TEST_CASE("importing a UTAU zip steps into its top folder and names the voice from character.txt") {
    VoiceRig rig;
    const Json voice = rig.import(rig.zip("teto.zip", kTeto));
    CHECK(voice.at("kind") == "utau");
    CHECK(voice.at("id") == "kasane-teto");
    CHECK(voice.at("name") == "Kasane Teto");
    CHECK(voice.at("author") == "Twindrill");
    CHECK(voice.at("image") == "teto.bmp");
    CHECK(voice.at("terms") == "Free for non-commercial use.");
    CHECK(voice.at("folder") == (rig.folder() / "kasane-teto").string());
    CHECK(std::filesystem::exists(rig.folder() / "kasane-teto" / "C5" / "oto.ini"));
    CHECK(entries(rig.folder()) == std::vector<std::string>{"kasane-teto"});
    CHECK(rig.registry.run("voice.list").at("voices").at(0).at("id") == "kasane-teto");
    CHECK(rig.registry.run("voice.terms", {{"voice", "kasane-teto"}}).at("terms") == "Free for non-commercial use.");
}

TEST_CASE("a Shift_JIS character.txt and Shift_JIS entry names decode to Japanese") {
    VoiceRig rig;
    const Json voice = rig.import(rig.zip("teto-jp.zip",
                                          {{kTetoShiftJis + "/character.txt", "name=" + kTetoShiftJis + "\r\n"},
                                           {kTetoShiftJis + "/oto.ini", "a.wav=a,0,0,0,0,0\r\n"}},
                                          false));
    CHECK(voice.at("kind") == "utau");
    if (QStringDecoder("Shift_JIS").isValid()) {
        CHECK(voice.at("name") == "テト");
        CHECK(voice.at("id") == "テト");
        CHECK(std::filesystem::exists(rig.folder() / std::filesystem::path(u8"テト") / "oto.ini"));
    } else {
        CHECK(voice.at("name") == voice.at("id"));
    }
}

TEST_CASE("importing a DiffSinger folder reads its character.yaml and readme") {
    VoiceRig rig;
    writeFiles(rig.path("Qixuan_v2.7.0"),
               {{"dsconfig.yaml", "phonemes: dsmain/phonemes.txt\n"},
                {"character.yaml", "name: \"Qixuan\"\nauthor: yqzhishen\nimage: qixuan.png\n"},
                {"README.md", "Read the terms before use."}});
    const Json voice = rig.registry.run("voice.importFolder", {{"path", rig.path("Qixuan_v2.7.0").string()}});
    CHECK(voice.at("kind") == "diffsinger");
    CHECK(voice.at("id") == "qixuan");
    CHECK(voice.at("author") == "yqzhishen");
    CHECK(voice.at("image") == "qixuan.png");
    CHECK(voice.at("terms") == "Read the terms before use.");
    CHECK(std::filesystem::exists(rig.path("Qixuan_v2.7.0") / "dsconfig.yaml"));
}

TEST_CASE("a voice without a name in its files takes the zip's name") {
    VoiceRig rig;
    CHECK(rig.import(rig.zip("Plain Voice.zip", {{"oto.ini", "a.wav=a,0,0,0,0,0\r\n"}})).at("id") == "plain-voice");
}

TEST_CASE("a zip entry that points outside its folder is refused and leaves nothing behind") {
    VoiceRig rig;
    CHECK_THROWS_WITH(rig.import(rig.zip("evil.zip", {{"voice/oto.ini", "x"}, {"../../evil.txt", "x"}})),
                      ContainsSubstring("outside its folder"));
    CHECK(entries(rig.folder()).empty());
    CHECK_FALSE(std::filesystem::exists(rig.path("evil.txt")));
}

TEST_CASE("a zip without a voicebank is refused and leaves nothing behind") {
    VoiceRig rig;
    CHECK_THROWS_WITH(rig.import(rig.zip("song.zip", {{"song/track.wav", "x"}})), ContainsSubstring("no voicebank"));
    CHECK(entries(rig.folder()).empty());
    CHECK_THROWS_WITH(rig.import(rig.path("song.zip").parent_path() / "missing.zip"), ContainsSubstring("no file"));
}

TEST_CASE("importing a different voice of an installed id is refused unless replace is true") {
    VoiceRig rig;
    rig.import(rig.zip("teto.zip", kTeto));
    Entries changed = kTeto;
    changed.emplace_back("Teto/A4/extra.wav", "x");
    const std::filesystem::path update = rig.zip("teto-2.zip", changed);
    CHECK_THROWS_WITH(rig.import(update), ContainsSubstring("replace: true"));
    CHECK(rig.import(update, true).at("id") == "kasane-teto");
    CHECK(std::filesystem::exists(rig.folder() / "kasane-teto" / "A4" / "extra.wav"));
    CHECK(entries(rig.folder()) == std::vector<std::string>{"kasane-teto"});
}

TEST_CASE("a voice whose files have the same sizes but other bytes is a different voice") {
    VoiceRig rig;
    rig.import(rig.zip("teto.zip", kTeto));
    Entries edited = kTeto;
    edited[2].second = "a.wav=a,0,0,0,0,1\r\n";
    REQUIRE(edited[2].second.size() == kTeto[2].second.size());
    const std::filesystem::path update = rig.zip("teto-2.zip", edited);
    CHECK_THROWS_WITH(rig.import(update), ContainsSubstring("replace: true"));
    const Json replaced = rig.import(update, true);
    CHECK(replaced.at("message") == "Installed Kasane Teto");
    std::ifstream text(rig.folder() / "kasane-teto" / "A4" / "oto.ini");
    CHECK(std::string(std::istreambuf_iterator<char>(text), {}) == edited[2].second);
}

TEST_CASE("importing the same voice again leaves the installed one alone and says so") {
    VoiceRig rig;
    CHECK(rig.import(rig.zip("teto.zip", kTeto)).at("message") == "Installed Kasane Teto");
    const Json again = rig.import(rig.path("teto.zip"));
    CHECK(again.at("id") == "kasane-teto");
    CHECK(again.at("message") == "Kasane Teto is installed already");
    CHECK(std::filesystem::exists(rig.folder() / "kasane-teto" / "C5" / "oto.ini"));
    CHECK(entries(rig.folder()) == std::vector<std::string>{"kasane-teto"});
}

TEST_CASE("a bank with its configs in a subfolder installs whole from a zip and from a folder") {
    VoiceRig rig;
    const Entries lunai = {
        {"aka-subaru-v170/credits.txt", "credits"},
        {"aka-subaru-v170/license.txt", "license"},
        {"aka-subaru-v170/configs/character.yaml", "name: Aka Subaru\nauthor: lunai\n"},
        {"aka-subaru-v170/configs/dsconfig.yaml", "acoustic: ../files/acoustic.onnx\n"},
        {"aka-subaru-v170/configs/dsdur/dsconfig.yaml", "languages: ../../files/languages.json\n"},
        {"aka-subaru-v170/configs/dspitch/dsconfig.yaml", "phonemes: ../../files/phonemes.json\n"},
        {"aka-subaru-v170/configs/dsvocoder/vocoder.yaml", "model: ../../tgm_hifigan/tgm_hifigan_v110.onnx\n"},
        {"aka-subaru-v170/files/languages.json", "{}"},
        {"aka-subaru-v170/files/phonemes.json", "{}"},
        {"aka-subaru-v170/files/acoustic.onnx", "model"},
        {"aka-subaru-v170/tgm_hifigan/tgm_hifigan_v110.onnx", "model"}};
    const auto checkInstalled = [&](const Json& voice) {
        const std::filesystem::path bank = rig.folder() / "aka-subaru";
        CHECK(voice.at("kind") == "diffsinger");
        CHECK(voice.at("id") == "aka-subaru");
        CHECK(voice.at("author") == "lunai");
        CHECK(voice.at("folder") == bank.string());
        CHECK(std::filesystem::exists(bank / "configs" / "dsdur" / ".." / ".." / "files" / "languages.json"));
        CHECK(std::filesystem::exists(bank / "configs" / "dsvocoder" / ".." / ".." / "tgm_hifigan" /
                                      "tgm_hifigan_v110.onnx"));
        CHECK(std::filesystem::exists(bank / "license.txt"));
        CHECK(rig.voices->find("aka-subaru").folder == bank / "configs");
        CHECK(rig.voices->find("aka-subaru").bank == bank);
    };
    checkInstalled(rig.import(rig.zip("aka.zip", lunai)));

    rig.registry.run("voice.remove", {{"voice", "aka-subaru"}, {"confirm", true}});
    CHECK(entries(rig.folder()).empty());
    writeFiles(rig.path("source"), lunai);
    checkInstalled(
        rig.registry.run("voice.importFolder", {{"path", (rig.path("source") / "aka-subaru-v170").string()}}));

    rig.registry.run("voice.remove", {{"voice", "aka-subaru"}, {"confirm", true}});
    CHECK(entries(rig.folder()).empty());
}

TEST_CASE("a bank with its models beside one config folder installs whole and reads its readme as terms") {
    VoiceRig rig;
    const Json voice =
        rig.import(rig.zip("bare.zip", {{"bare-v1/readme.txt", "sing freely"},
                                        {"bare-v1/acoustic.onnx", "model"},
                                        {"bare-v1/configs/character.yaml", "name: Bare\n"},
                                        {"bare-v1/configs/dsconfig.yaml", "acoustic: ../acoustic.onnx\n"}}));
    const std::filesystem::path bank = rig.folder() / "bare";
    CHECK(voice.at("folder") == bank.string());
    CHECK(voice.at("terms") == "sing freely");
    CHECK(std::filesystem::exists(bank / "acoustic.onnx"));
    CHECK(rig.voices->find("bare").folder == bank / "configs");
}

TEST_CASE("a bank with two subfolders that hold a dsconfig.yaml is refused and both are named") {
    VoiceRig rig;
    CHECK_THROWS_WITH(rig.import(rig.zip("twins.zip", {{"twins/alpha/dsconfig.yaml", "x"},
                                                       {"twins/beta/dsconfig.yaml", "x"},
                                                       {"twins/alpha/dsdur/dsconfig.yaml", "x"}})),
                      ContainsSubstring("several voicebanks (alpha, beta)"));
    CHECK(entries(rig.folder()).empty());
}

TEST_CASE("removing a voice asks for confirm and deletes its folder") {
    VoiceRig rig;
    rig.import(rig.zip("teto.zip", kTeto));
    CHECK_THROWS_WITH(rig.registry.run("voice.remove", {{"voice", "kasane-teto"}}), ContainsSubstring("confirm"));
    CHECK(rig.registry.run("voice.remove", {{"voice", "kasane-teto"}, {"confirm", true}}).at("voices").empty());
    CHECK(entries(rig.folder()).empty());
    CHECK_THROWS_WITH(rig.registry.run("voice.remove", {{"voice", "kasane-teto"}, {"confirm", true}}),
                      ContainsSubstring("no voice kasane-teto"));
}

TEST_CASE("a service run refuses to import, install or remove voices and lists the limit") {
    VoiceRig rig;
    rig.import(rig.zip("teto.zip", kTeto));
    rig.registry.setLimits({.voiceInstall = false});
    CHECK_THROWS_WITH(rig.import(rig.path("teto.zip"), true), ContainsSubstring("EMERICK_VOICE_INSTALL=1"));
    CHECK_THROWS_AS(rig.registry.run("voice.install", {{"url", "https://example.com/a.zip"}}), AppError);
    CHECK_THROWS_AS(rig.registry.run("voice.remove", {{"voice", "kasane-teto"}, {"confirm", true}}), AppError);
    CHECK(rig.registry.limitsState().at("voiceInstall") == false);
    CHECK(entries(rig.folder()) == std::vector<std::string>{"kasane-teto"});
}

TEST_CASE("installing from a url downloads the zip, checks its sha256 and imports it") {
    VoiceRig rig;
    const std::filesystem::path zip = rig.zip("teto.zip", kTeto);
    const std::string url = QUrl::fromLocalFile(QString::fromStdString(zip.string())).toString().toStdString();
    CHECK_THROWS_WITH(
        rig.registry.run("voice.install", {{"url", url}, {"sha256", std::string(64, '0')}, {"wait", true}}),
        ContainsSubstring("does not match its sha256"));
    CHECK(entries(rig.folder()).empty());
    CHECK(rig.registry.run("voice.list").at("downloads").at(0).at("state") == "failed");

    const Json voice = rig.registry.run("voice.install", {{"url", url}, {"sha256", sha256Of(zip)}, {"wait", true}});
    CHECK(voice.at("id") == "kasane-teto");
    CHECK(entries(rig.folder()) == std::vector<std::string>{"kasane-teto"});
    CHECK(rig.registry.run("voice.list").at("downloads").empty());
}

TEST_CASE("installing from a url that sends a web page asks to download it in a browser") {
    VoiceRig rig;
    const std::filesystem::path page = rig.path("terms.zip");
    std::ofstream(page) << "<html>Read the terms first</html>";
    const std::string url = QUrl::fromLocalFile(QString::fromStdString(page.string())).toString().toStdString();
    CHECK_THROWS_WITH(rig.registry.run("voice.install", {{"url", url}, {"wait", true}}),
                      ContainsSubstring("open it in a browser"));
    CHECK(entries(rig.folder()).empty());
    const Json failed = rig.registry.run("voice.list").at("downloads").at(0);
    CHECK(failed.at("name") == "terms.zip");
    CHECK(failed.at("state") == "failed");

    const std::filesystem::path rar = rig.path("teto.rar");
    std::ofstream(rar) << "Rar!";
    CHECK_THROWS_WITH(
        rig.registry.run("voice.install",
                         {{"url", QUrl::fromLocalFile(QString::fromStdString(rar.string())).toString().toStdString()},
                          {"wait", true}}),
        ContainsSubstring("cannot open; download the voicebank as a .zip"));
    CHECK(entries(rig.folder()).empty());
}

TEST_CASE("cancelling a voice download leaves nothing behind") {
    VoiceRig rig;
    const std::string url =
        QUrl::fromLocalFile(QString::fromStdString(rig.zip("teto.zip", kTeto).string())).toString().toStdString();
    CHECK(rig.registry.run("voice.install", {{"url", url}}).at("downloads").at(0).at("state") == "downloading");
    rig.registry.run("voice.cancel", {{"download", url}});
    REQUIRE(processUntil([&] { return !rig.voices->busy(url); }));
    CHECK(entries(rig.folder()).empty());
    const Json failed = rig.registry.run("voice.list").at("downloads").at(0);
    CHECK_THAT(failed.at("error").get<std::string>(), ContainsSubstring("cancelled"));
    rig.registry.run("voice.cancel", {{"download", url}});
    CHECK(rig.registry.run("voice.list").at("downloads").empty());
}

TEST_CASE("cancelling a voice install while it extracts leaves nothing behind") {
    VoiceRig rig;
    std::mt19937 noise(7);
    Entries files{{"Big/oto.ini", "a.wav=a,0,0,0,0,0\r\n"}};
    for (int index = 0; index < 8; ++index) {
        std::string samples(std::size_t{4} << 20, '\0');
        for (char& sample : samples) {
            sample = static_cast<char>(noise());
        }
        files.emplace_back("Big/" + std::to_string(index) + ".wav", std::move(samples));
    }
    const std::string url =
        QUrl::fromLocalFile(QString::fromStdString(rig.zip("big.zip", files).string())).toString().toStdString();
    rig.registry.run("voice.install", {{"url", url}});
    // One pass of the event loop at a time, so we see the extraction before the slot that ends it runs.
    const auto extracting = [&] { return rig.voices->listJson().at("downloads").at(0).at("state") == "extracting"; };
    QElapsedTimer timer;
    timer.start();
    while (rig.voices->busy(url) && !extracting() && !timer.hasExpired(10000)) {
        QCoreApplication::processEvents();
    }
    REQUIRE(extracting());
    rig.registry.run("voice.cancel", {{"download", url}});
    REQUIRE(processUntil([&] { return !rig.voices->busy(url); }, 10000));
    CHECK(entries(rig.folder()).empty());
    CHECK_THAT(rig.voices->listJson().at("downloads").at(0).at("error").get<std::string>(),
               ContainsSubstring("cancelled"));
}

TEST_CASE("an extraction stops once its stop flag is set") {
    VoiceRig rig;
    const std::atomic<bool> stop = true;
    CHECK_THROWS_WITH(extractZip(rig.zip("teto.zip", kTeto), rig.path("out"), stop), ContainsSubstring("stopped"));
    CHECK(entries(rig.path("out")).empty());
}

TEST_CASE("a zip fits on the disk only with a margin of free space to spare") {
    constexpr std::uint64_t kGb = std::uint64_t{1} << 30;
    CHECK(fitsOnDisk(kGb, 2 * kGb));
    CHECK_FALSE(fitsOnDisk(2 * kGb, 2 * kGb));
    CHECK_FALSE(fitsOnDisk(3 * kGb, 2 * kGb));
    CHECK_FALSE(fitsOnDisk(std::numeric_limits<std::uint64_t>::max(), 2 * kGb));
}

TEST_CASE("a file url outside the agent read root is refused") {
    VoiceRig rig;
    const std::filesystem::path inside = rig.path("inside");
    std::filesystem::create_directories(inside);
    rig.registry.setAgentRoots({.read = std::filesystem::canonical(inside), .write = std::nullopt});
    const std::string outside =
        QUrl::fromLocalFile(QString::fromStdString(rig.zip("teto.zip", kTeto).string())).toString().toStdString();
    CHECK_THROWS_WITH(rig.registry.run("voice.install", {{"url", outside}}, ActionSource::Mcp),
                      ContainsSubstring("outside"));
    CHECK_THROWS_WITH(rig.registry.run("voice.install", {{"url", "ftp://example.com/a.zip"}}),
                      ContainsSubstring("http, https or file"));
    CHECK_FALSE(rig.voices->busy(outside));
}

TEST_CASE("a folder import leaves out symlinks") {
    VoiceRig rig;
    writeFiles(rig.path("Linked"), {{"oto.ini", "a.wav=a,0,0,0,0,0\r\n"}});
    writeFiles(rig.path("secret"), {{"key.txt", "secret"}});
    std::filesystem::create_symlink(rig.path("secret") / "key.txt", rig.path("Linked") / "key.txt");
    std::filesystem::create_directory_symlink(rig.path("secret"), rig.path("Linked") / "secret");
    const Json voice = rig.registry.run("voice.importFolder", {{"path", rig.path("Linked").string()}});
    CHECK(entries(voice.at("folder").get<std::string>()) == std::vector<std::string>{"oto.ini"});

    std::filesystem::create_directory_symlink(rig.path("Linked"), rig.path("Shortcut"));
    const Json linked =
        rig.registry.run("voice.importFolder", {{"path", rig.path("Shortcut").string()}, {"replace", true}});
    CHECK(entries(linked.at("folder").get<std::string>()) == std::vector<std::string>{"oto.ini"});
}

TEST_CASE("OpenUtau's index lists its singers only while voices.openUtauIndex is on") {
    VoiceRig rig;
    const Json off = rig.registry.run("voice.catalog");
    CHECK(off.at("singers").empty());
    CHECK_THAT(off.at("message").get<std::string>(), ContainsSubstring("voices.openUtauIndex"));
    CHECK_THROWS_WITH(rig.registry.run("voice.install", {{"singer", "qixuan-2-7-0"}}),
                      ContainsSubstring("voices.openUtauIndex"));

    rig.registry.setSetting(kOpenUtauIndexSetting, true);
    const Json singers = rig.registry.run("voice.catalog").at("singers");
    REQUIRE(singers.size() == 3);
    const Json& qixuan = singers.at(2);
    CHECK(qixuan.at("id") == "qixuan-2-7-0");
    CHECK(qixuan.at("name") == "Qixuan_v2.7.0");
    CHECK(qixuan.at("kinds") == Json{"diffsinger"});
    CHECK(qixuan.at("languages") == Json{"zh", "en", "ja"});
    CHECK(qixuan.at("authors") == Json{"yqzhishen"});
    CHECK(qixuan.at("homepage") == "https://github.com/yqzhishen/qixuan-diffsinger");
    CHECK(qixuan.at("installable") == true);
    const Json& adachi = singers.at(0);
    CHECK(adachi.at("kinds") == Json{"utau"});
    CHECK(adachi.at("installable") == false);
    CHECK_THAT(adachi.at("page").get<std::string>(), ContainsSubstring("dropbox.com"));
    CHECK_THROWS_WITH(rig.registry.run("voice.install", {{"singer", "adachi-rei-cv"}}),
                      ContainsSubstring("no direct download"));
}

TEST_CASE("an index without items is refused") {
    CHECK_THROWS_AS(parseSingerIndex(Json::array()), AppError);
    CHECK(parseSingerIndex({{"items", Json::array({{{"id", "x"}}})}}).empty());
}

TEST_CASE("a voice id keeps letters and digits and joins the rest with dashes") {
    CHECK(voiceId("Kasane Teto (CV) v2.0") == "kasane-teto-cv-v2-0");
    CHECK(voiceId("足立レイ UTAU") == "足立レイ-utau");
    CHECK(voiceId("???") == "voice");
}

TEST_CASE("a profile run keeps its voices in the profile unless EMERICK_VOICE_DIR names a folder") {
    const QByteArray saved = qgetenv("EMERICK_VOICE_DIR");
    qunsetenv("EMERICK_VOICE_DIR");
    CHECK(voiceFolder("/profile") == std::filesystem::path{"/profile/voices"});
    qputenv("EMERICK_VOICE_DIR", "/data/voices");
    CHECK(voiceFolder("/profile") == std::filesystem::path{"/data/voices"});
    if (saved.isEmpty()) {
        qunsetenv("EMERICK_VOICE_DIR");
    } else {
        qputenv("EMERICK_VOICE_DIR", saved);
    }
}

TEST_CASE("a DiffSinger voice lists its vocoder, which voice.installVocoder downloads into the vocoder folder") {
    const QTemporaryDir packages;
    const std::filesystem::path package = std::filesystem::path{packages.path().toStdString()} / "hifigan.oudep";
    writeZip(package, {{"vocoder.yaml", "name: hifigan\nmodel: hifigan.onnx\n"}, {"hifigan.onnx", "model"}});
    VoiceRig rig({{.name = "hifigan", .url = fileUrl(package), .sha256 = sha256Of(package), .terms = "Credit us."}});
    writeFiles(rig.path("Singer"), {{"dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: hifigan\n"}});
    const Json voice = rig.registry.run("voice.importFolder", {{"path", rig.path("Singer").string()}});
    CHECK(voice.at("vocoder") ==
          Json{{"name", "hifigan"}, {"installed", false}, {"installable", true}, {"terms", "Credit us."}});
    rig.import(rig.zip("teto.zip", kTeto));
    CHECK(rig.registry.run("voice.list").at("voices").at(0).at("vocoder").is_null());
    CHECK_THROWS_WITH(rig.registry.run("voice.installVocoder", {{"voice", "kasane-teto"}}),
                      ContainsSubstring("without a vocoder"));

    rig.registry.setLimits({.voiceInstall = false});
    CHECK_THROWS_WITH(rig.registry.run("voice.installVocoder", {{"voice", "singer"}}),
                      ContainsSubstring("EMERICK_VOICE_INSTALL=1"));
    rig.registry.setLimits({});

    const Json installed = rig.registry.run("voice.installVocoder", {{"voice", "singer"}, {"wait", true}});
    CHECK(installed.at("vocoder").at("installed") == true);
    CHECK(std::filesystem::exists(rig.folder() / ".dependencies" / "hifigan" / "hifigan.onnx"));
    CHECK(rig.registry.run("voice.list").at("voices").at(1).at("vocoder").at("installed") == true);
    CHECK(rig.registry.run("voice.list").at("downloads").empty());
    CHECK_THROWS_WITH(rig.registry.run("voice.installVocoder", {{"voice", "singer"}}),
                      ContainsSubstring("installed already"));
}

TEST_CASE("a vocoder Emerick knows no download of is refused and named") {
    VoiceRig rig;
    writeFiles(rig.path("Singer"), {{"dsconfig.yaml", "vocoder: rare_vocoder\n"}});
    const Json voice = rig.registry.run("voice.importFolder", {{"path", rig.path("Singer").string()}});
    CHECK(voice.at("vocoder").at("installable") == false);
    CHECK_THROWS_WITH(rig.registry.run("voice.installVocoder", {{"voice", "singer"}}),
                      ContainsSubstring("rare_vocoder"));
}

TEST_CASE("opening the voices shows the voices tab of the libraries dialog") {
    VoiceRig rig;
    rig.registry.run("voice.open");
    CHECK(rig.nav.librariesOpen());
    CHECK(rig.nav.voicesShown());
}
