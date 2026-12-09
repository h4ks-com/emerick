#include "diffsinger_models.hpp"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace emerick::vocal;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

bool declares(const std::vector<std::string>& inputs, const std::string& name) {
    return std::ranges::contains(inputs, name);
}

struct EmbeddingFolder {
    EmbeddingFolder()
        : path(std::filesystem::temp_directory_path() / ("emerick-embed-" + std::to_string(std::random_device{}()))) {
        std::filesystem::create_directories(path);
    }
    EmbeddingFolder(const EmbeddingFolder&) = delete;
    EmbeddingFolder& operator=(const EmbeddingFolder&) = delete;
    EmbeddingFolder(EmbeddingFolder&&) = delete;
    EmbeddingFolder& operator=(EmbeddingFolder&&) = delete;
    ~EmbeddingFolder() { std::filesystem::remove_all(path); }

    void write(const std::string& name, float value) const {
        std::string bytes(sizeof value, '\0');
        std::memcpy(bytes.data(), &value, sizeof value);
        std::ofstream(path / (name + ".emb"), std::ios::binary) << bytes;
    }

    [[nodiscard]] ModelConfig config(std::vector<std::string> speakers) const {
        ModelConfig made;
        made.folder = path;
        made.hiddenSize = 1;
        made.speakers = std::move(speakers);
        return made;
    }

    std::filesystem::path path;
};

}  // namespace

TEST_CASE("an acoustic model gets the expression values it declares among its inputs, and no others") {
    const Expression expression{
        .gender = 50.0, .velocity = 200.0, .breathiness = 3.0, .energy = 4.0, .tension = 5.0, .voicing = 6.0};
    const std::vector<std::string> inputs{"tokens", "gender", "velocity"};
    const Tensors both =
        expressionInputs(expression, {-20.0, 20.0}, 4, [&](const std::string& name) { return declares(inputs, name); });
    CHECK(both.size() == 2);
    CHECK(both.contains("gender"));
    CHECK(both.contains("velocity"));

    const std::vector<std::string> undeclared{"tokens", "f0", "energy"};
    CHECK(expressionInputs(expression, {-20.0, 20.0}, 3, [&](const std::string& name) {
              return declares(undeclared, name);
          }).empty());
}

TEST_CASE("gender is a share of the key shift range, each side by its own, and a positive gender shifts down") {
    const auto gender = [](double value, std::array<double, 2> range) {
        return floatsOf(expressionInputs({.gender = value}, range, 1,
                                         [](const std::string& name) { return name == "gender"; })
                            .at("gender"))
            .front();
    };
    CHECK(gender(0.0, {-20.0, 20.0}) == Approx(0.0));
    CHECK(gender(50.0, {-20.0, 20.0}) == Approx(-0.3));
    CHECK(gender(-50.0, {-20.0, 20.0}) == Approx(0.3));
    CHECK(gender(100.0, {-10.0, 20.0}) == Approx(-1.2));
    CHECK(gender(-100.0, {-10.0, 20.0}) == Approx(0.6));
    CHECK(gender(100.0, {0.0, 0.0}) == Approx(0.0));
}

TEST_CASE("velocity doubles the speed for each 100 above 100") {
    const auto speed = [](double value) {
        return floatsOf(expressionInputs({.velocity = value}, {}, 1,
                                         [](const std::string& name) { return name == "velocity"; })
                            .at("velocity"))
            .front();
    };
    CHECK(speed(100.0) == Approx(1.0));
    CHECK(speed(200.0) == Approx(2.0));
    CHECK(speed(0.0) == Approx(0.5));
}

TEST_CASE("expression offsets move only the variance curves the model predicted, as OpenUtau scales them") {
    std::map<std::string, std::vector<float>> curves{
        {"energy", {-10.0F, -1.0F}}, {"tension", {9.0F}}, {"voicing", {-10.0F}}};
    offsetVariances(curves, {.breathiness = 5.0, .energy = 50.0, .tension = 20.0, .voicing = 50.0});
    CHECK(curves.size() == 3);
    CHECK(curves.at("energy") == std::vector<float>{-4.0F, 0.0F});
    CHECK(curves.at("tension") == std::vector<float>{10.0F});
    CHECK(curves.at("voicing")[0] == Approx(-16.0));
}

TEST_CASE("every model switches speaker together, and A to B to A gives back A's embeddings") {
    const EmbeddingFolder folder;
    folder.write("A", 1.0F);
    folder.write("B", 2.0F);
    const ModelConfig first = folder.config({"A", "B"});
    const ModelConfig second = folder.config({"A", "B"});
    ModelPhonemes firstPhonemes;
    ModelPhonemes secondPhonemes;
    const std::vector<SpeakerModel> models{{&firstPhonemes, &first}, {&secondPhonemes, &second}};

    useSpeaker(models, "B");
    CHECK(firstPhonemes.speaker.value() == std::vector<float>{2.0F});
    CHECK(secondPhonemes.speaker.value() == std::vector<float>{2.0F});
    useSpeaker(models, "A");
    CHECK(firstPhonemes.speaker.value() == std::vector<float>{1.0F});
    CHECK(secondPhonemes.speaker.value() == std::vector<float>{1.0F});
}

TEST_CASE("a speaker one model lacks leaves every model as it was") {
    const EmbeddingFolder folder;
    folder.write("A", 1.0F);
    folder.write("B", 2.0F);
    const ModelConfig both = folder.config({"A", "B"});
    const ModelConfig onlyA = folder.config({"A"});
    ModelPhonemes bothPhonemes;
    ModelPhonemes onlyAPhonemes;
    const std::vector<SpeakerModel> models{{&bothPhonemes, &both}, {&onlyAPhonemes, &onlyA}};
    useSpeaker(models, "A");

    CHECK_THROWS_WITH(useSpeaker(models, "B"), ContainsSubstring("no speaker B"));
    CHECK(bothPhonemes.speaker.value() == std::vector<float>{1.0F});
    CHECK(onlyAPhonemes.speaker.value() == std::vector<float>{1.0F});
}
