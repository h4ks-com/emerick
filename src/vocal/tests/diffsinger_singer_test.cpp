#include "emerick/vocal/diffsinger_singer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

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
