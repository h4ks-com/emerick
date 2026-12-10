#include "emerick/vocal/diffsinger_singer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "cmudict.hpp"
#include "diffsinger_config.hpp"

using namespace emerick::vocal;
using Catch::Matchers::ContainsSubstring;

namespace {

struct TemporaryFolder {
    TemporaryFolder()
        : path(std::filesystem::temp_directory_path() / ("emerick-vocal-" + std::to_string(std::random_device{}()))) {
        std::filesystem::create_directories(path);
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    TemporaryFolder(TemporaryFolder&&) = delete;
    TemporaryFolder& operator=(TemporaryFolder&&) = delete;
    ~TemporaryFolder() { std::filesystem::remove_all(path); }

    void write(const std::string& name, const std::string& text) const {
        std::filesystem::create_directories((path / name).parent_path());
        std::ofstream(path / name) << text;
    }

    std::filesystem::path path;
};

}  // namespace

TEST_CASE("a DiffSinger singer names its missing vocoder and says to install it") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml",
                 "acoustic: acoustic.onnx\nvocoder: pc_nsf_hifigan_44.1k_hop512_128bin_2025.02\n");
    folder.write("voice/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    CHECK_THROWS_WITH(openDiffSinger(folder.path / "voice", folder.path / "dependencies"),
                      ContainsSubstring("pc_nsf_hifigan_44.1k_hop512_128bin_2025.02") && ContainsSubstring("install"));
}

TEST_CASE("a folder without dsconfig.yaml or without a duration model is no DiffSinger voice") {
    const TemporaryFolder folder;
    folder.write("utau/oto.ini", "a.wav=a,0,0,0,0,0\n");
    CHECK_THROWS_WITH(openDiffSinger(folder.path / "utau", folder.path), ContainsSubstring("no DiffSinger voicebank"));
    folder.write("voice/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: v\n");
    CHECK_THROWS_WITH(openDiffSinger(folder.path / "voice", folder.path), ContainsSubstring("no dsdur"));
}

TEST_CASE("a DiffSinger singer lists the languages of its duration model") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: v\n");
    folder.write("voice/dsdur/dsconfig.yaml",
                 "linguistic: linguistic.onnx\ndur: dur.onnx\nlanguages: languages.json\n");
    folder.write("voice/dsdur/languages.json", R"({"ja": 2, "en": 1})");
    folder.write("voice/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    CHECK(openDiffSinger(folder.path / "voice", folder.path)->languages() == std::vector<std::string>{"en", "ja"});
}

TEST_CASE("a DiffSinger singer without a languages file lists the languages of its dsdict files") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: v\n");
    folder.write("voice/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    folder.write("voice/dsdur/dsdict.yaml", "symbols: []\n");
    folder.write("voice/dsdur/dsdict-ja.yaml", "symbols: []\n");
    folder.write("voice/dsdur/dsdict-en.yaml", "symbols: []\n");
    folder.write("voice/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    CHECK(openDiffSinger(folder.path / "voice", folder.path)->languages() == std::vector<std::string>{"en", "ja"});
}

TEST_CASE("a DiffSinger singer lists the speakers of its acoustic model by name") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: v\nspeakers:\n- emb/Root\n- emb/Nectar\n");
    folder.write("voice/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    folder.write("voice/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    CHECK(openDiffSinger(folder.path / "voice", folder.path)->speakers() == std::vector<std::string>{"Root", "Nectar"});
}

TEST_CASE("a speaker's embedding is the one its name picks, the first for no name, and an unknown name throws") {
    const TemporaryFolder folder;
    const auto embedding = [](float value) {
        std::string bytes(sizeof value, '\0');
        std::memcpy(bytes.data(), &value, sizeof value);
        return bytes;
    };
    folder.write("voice/emb/Root.emb", embedding(1.0F));
    folder.write("voice/emb/Nectar.emb", embedding(2.0F));
    ModelConfig config;
    config.folder = folder.path / "voice";
    config.hiddenSize = 1;
    config.speakers = {"emb/Root", "emb/Nectar"};
    CHECK(readSpeakerEmbedding(config, "").value() == std::vector<float>{1.0F});
    CHECK(readSpeakerEmbedding(config, "Nectar").value() == std::vector<float>{2.0F});
    CHECK_THROWS_WITH(readSpeakerEmbedding(config, "Zed"), ContainsSubstring("no speaker Zed"));
    config.speakers.clear();
    CHECK_FALSE(readSpeakerEmbedding(config, "Nectar"));
}

TEST_CASE("a DiffSinger singer lists only the speakers every model that has speakers has") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml",
                 "acoustic: acoustic.onnx\nvocoder: v\nspeakers:\n- emb/Root\n- emb/Nectar\n- emb/Fragrance\n");
    folder.write("voice/dsdur/dsconfig.yaml",
                 "linguistic: linguistic.onnx\ndur: dur.onnx\nspeakers:\n- emb/Nectar\n- emb/Root\n");
    folder.write("voice/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    CHECK(openDiffSinger(folder.path / "voice", folder.path)->speakers() == std::vector<std::string>{"Root", "Nectar"});
}

TEST_CASE("a DiffSinger singer takes the expression fields its acoustic config turns on") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml",
                 "acoustic: acoustic.onnx\nvocoder: v\nuse_key_shift_embed: true\nuse_speed_embed: true\n"
                 "use_energy_embed: false\nuse_tension_embed: true\n"
                 "augmentation_args:\n  random_pitch_shifting:\n    range:\n    - -20.0\n    - 20.0\n");
    folder.write("voice/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    folder.write("voice/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    CHECK(openDiffSinger(folder.path / "voice", folder.path)->expressionFields() ==
          std::vector<std::string>{"gender", "velocity", "tension"});
}

TEST_CASE("a DiffSinger singer takes no gender without the key shift range its acoustic model was trained with") {
    const TemporaryFolder folder;
    folder.write("voice/dsconfig.yaml",
                 "acoustic: acoustic.onnx\nvocoder: v\nuse_key_shift_embed: true\nuse_speed_embed: true\n");
    folder.write("voice/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    folder.write("voice/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    CHECK(openDiffSinger(folder.path / "voice", folder.path)->expressionFields() ==
          std::vector<std::string>{"velocity"});
}

TEST_CASE("a bank with its configs in a subfolder resolves the files they name anywhere inside the bank") {
    const TemporaryFolder folder;
    folder.write("bank/configs/dsconfig.yaml", "acoustic: ../files/acoustic.onnx\nvocoder: v\n");
    folder.write("bank/configs/dsdur/dsconfig.yaml",
                 "linguistic: linguistic.onnx\ndur: dur.onnx\nlanguages: ../../files/languages.json\n");
    folder.write("bank/configs/dsvocoder/vocoder.yaml", "model: ../../tgm_hifigan/tgm.onnx\n");
    folder.write("bank/files/languages.json", R"({"ja": 2, "en": 1})");
    folder.write("bank/tgm_hifigan/tgm.onnx", "model");
    const std::filesystem::path bank = folder.path / "bank";
    CHECK(openDiffSinger(bank / "configs", folder.path, bank)->languages() == std::vector<std::string>{"en", "ja"});
    CHECK(readVocoderConfig(bank / "configs" / "dsvocoder", bank).model ==
          bank / "configs" / "dsvocoder" / ".." / ".." / "tgm_hifigan" / "tgm.onnx");
}

TEST_CASE("a file a config names outside the bank is refused when the singer opens") {
    const TemporaryFolder folder;
    folder.write("secret.json", "{}");
    folder.write("bank/configs/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: v\n");
    folder.write("bank/configs/dsdur/dsconfig.yaml",
                 "linguistic: linguistic.onnx\ndur: dur.onnx\nlanguages: ../../../secret.json\n");
    folder.write("bank/configs/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    const std::filesystem::path bank = folder.path / "bank";
    CHECK_THROWS_WITH(openDiffSinger(bank / "configs", folder.path, bank),
                      ContainsSubstring("outside the voice folder"));

    folder.write("bank/configs/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    folder.write("bank/configs/dsvocoder/vocoder.yaml", "model: ../../../secret.json\n");
    CHECK_THROWS_WITH(openDiffSinger(bank / "configs", folder.path, bank),
                      ContainsSubstring("outside the voice folder"));
}

TEST_CASE("an absolute path, a sibling folder that shares the bank's name as a prefix and a link are refused") {
    const TemporaryFolder folder;
    folder.write("secret.json", "{}");
    folder.write("aka-evil/languages.json", "{}");
    folder.write("aka/configs/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: v\n");
    folder.write("aka/configs/dsvocoder/vocoder.yaml", "model: model.onnx\n");
    const std::filesystem::path bank = folder.path / "aka";
    const auto opens = [&](const std::string& languages) {
        folder.write("aka/configs/dsdur/dsconfig.yaml",
                     "linguistic: linguistic.onnx\ndur: dur.onnx\nlanguages: " + languages + "\n");
        return openDiffSinger(bank / "configs", folder.path, bank);
    };
    CHECK_THROWS_WITH(opens((folder.path / "secret.json").string()), ContainsSubstring("outside the voice folder"));
    CHECK_THROWS_WITH(opens("../../../aka-evil/languages.json"), ContainsSubstring("outside the voice folder"));

    std::filesystem::create_symlink(folder.path / "secret.json", bank / "configs" / "dsdur" / "link.json");
    CHECK_THROWS_WITH(opens("link.json"), ContainsSubstring("outside the voice folder"));
    std::filesystem::create_symlink(folder.path / "missing.json", bank / "configs" / "dsdur" / "dangling.json");
    CHECK_THROWS_WITH(opens("dangling.json"), ContainsSubstring("link to a file that is missing"));
    std::filesystem::create_directory_symlink(folder.path / "missing", bank / "configs" / "dsdur" / "gone");
    CHECK_THROWS_WITH(opens("gone/languages.json"), ContainsSubstring("link to a file that is missing"));
}

TEST_CASE("a vocoder name that is no single folder name is refused") {
    const TemporaryFolder folder;
    folder.write("dependencies/evil/vocoder.yaml", "model: model.onnx\n");
    folder.write("voice/dsdur/dsconfig.yaml", "linguistic: linguistic.onnx\ndur: dur.onnx\n");
    const std::vector<std::string> names{"../evil", "sub/evil", "..", (folder.path / "dependencies" / "evil").string()};
    for (const std::string& name : names) {
        folder.write("voice/dsconfig.yaml", "acoustic: acoustic.onnx\nvocoder: " + name + "\n");
        CHECK_THROWS_WITH(openDiffSinger(folder.path / "voice", folder.path / "dependencies" / "unused"),
                          ContainsSubstring("no vocoder folder name"));
    }
}

TEST_CASE("English words use CMUdict for English and for a voice with no language list, and no other language does") {
    CHECK(cmudictFor("en") == &bundledCmuDict());
    CHECK(cmudictFor("") == &bundledCmuDict());
    CHECK(cmudictFor("ja") == nullptr);
}

TEST_CASE("an empty speaker is the first speaker every model lists, whatever order each lists its own") {
    CHECK(resolvedSpeaker({"Root", "Nectar"}, "") == "Root");
    CHECK(resolvedSpeaker({"Root", "Nectar"}, "Nectar") == "Nectar");
    CHECK(resolvedSpeaker({}, "").empty());
}
