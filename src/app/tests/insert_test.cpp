#include <sndfile.h>

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "emerick/app/automation_params.hpp"
#include "emerick/app/effect_catalog.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/track_list_model.hpp"
#include "emerick/engine/sound_file.hpp"
#include "project_rig.hpp"

using namespace emerick;
using namespace emerick::app;
using namespace emerick::app::test;
using Catch::Approx;

namespace {

const model::Track& trackOf(const ProjectRig& rig, const std::string& id) {
    return *rig.controller->project().track(model::TrackId{id});
}

float sampleAt(const std::filesystem::path& path, core::Frames frame) {
    SF_INFO info{};
    SNDFILE* file = engine::openSoundFile(path, SFM_READ, &info);
    REQUIRE(file != nullptr);
    std::vector<float> samples(static_cast<std::size_t>(info.channels));
    sf_seek(file, frame, SEEK_SET);
    sf_readf_float(file, samples.data(), 1);
    sf_close(file);
    return samples.at(0);
}

}  // namespace

TEST_CASE("an insert adds with its effect's defaults, edits its params and bypass, and each edit undoes in one step") {
    ProjectRig rig;
    const std::string vox = rig.run("track.addAudio", {{"name", "Vox"}}).at("id");
    const Json added = rig.run("insert.add", {{"track", vox}, {"type", "eq"}});
    const std::string eq = added.at("id");
    CHECK(added.at("track") == vox);
    CHECK(added.at("title") == "Channel EQ");
    CHECK(added.at("params").at("peak2Freq") == 1000.0);
    CHECK(rig.controller->project().undoName() == "add Channel EQ");

    CHECK(rig.run("insert.setParam", {{"insert", eq}, {"param", "peak2Gain"}, {"value", 6}})
              .at("params")
              .at("peak2Gain") == 6.0);
    CHECK(rig.run("insert.setParam", {{"insert", eq}, {"param", "peak2Gain"}, {"value", 99}})
              .at("params")
              .at("peak2Gain") == 24.0);
    CHECK(rig.run("insert.setParam", {{"param", eq + ".lowCutSlope"}, {"value", "36 dB/oct"}})
              .at("params")
              .at("lowCutSlope") == 2.0);
    rig.run("project.undo");
    CHECK(trackOf(rig, vox).inserts.front().params.at("lowCutSlope") == 0.0);
    CHECK_THROWS_AS(rig.run("insert.setParam", {{"insert", eq}, {"param", "wobble"}, {"value", 1}}), AppError);
    CHECK_THROWS_AS(rig.run("insert.setParam", {{"insert", "nope"}, {"param", "peak2Gain"}, {"value", 1}}), AppError);

    CHECK(rig.run("insert.setBypass", {{"insert", eq}}).at("bypass") == true);
    CHECK(rig.run("insert.setBypass", {{"insert", eq}, {"value", false}}).at("bypass") == false);

    const std::string verb = rig.run("insert.add", {{"track", vox}, {"type", "reverb"}, {"index", 0}}).at("id");
    CHECK(trackOf(rig, vox).inserts.front().id == model::InsertId{verb});
    rig.run("insert.move", {{"insert", verb}, {"index", 5}});
    CHECK(trackOf(rig, vox).inserts.back().id == model::InsertId{verb});
    const Json state = projectState(*rig.controller).at("tracks").at(0).at("inserts");
    CHECK(state.at(0).at("id") == eq);
    CHECK(state.at(1).at("type") == "reverb");

    rig.run("insert.remove", {{"insert", eq}});
    CHECK(trackOf(rig, vox).inserts.size() == 1);
    rig.run("project.undo");
    CHECK(trackOf(rig, vox).inserts.size() == 2);

    const std::string keys = rig.run("track.addMidi").at("id");
    CHECK_THROWS_AS(rig.run("insert.add", {{"track", keys}, {"type", "eq"}}), AppError);
    CHECK_THROWS_AS(rig.run("insert.add", {{"track", vox}, {"type", "flanger"}}), AppError);
    const std::string bus = rig.run("track.addBus").at("id");
    CHECK(rig.run("insert.add", {{"track", bus}, {"type", "delay"}}).at("track") == bus);
}

TEST_CASE("the insert editor opens on the insert, and a duplicated track gets its own insert ids") {
    ProjectRig rig;
    const std::string vox = rig.run("track.addAudio").at("id");
    const std::string eq = rig.run("insert.add", {{"track", vox}, {"type", "eq"}}).at("id");
    rig.run("insert.edit", {{"insert", eq}});
    CHECK(rig.nav.editingInserts() == QStringList{qs(eq)});
    rig.run("insert.closeEditor");
    CHECK(rig.nav.editingInserts().isEmpty());
    CHECK_NOTHROW(rig.registry.run("insert.closeEditor", {}, ActionSource::Lua));

    const std::string copy = rig.run("track.duplicate", {{"track", vox}}).at("id");
    CHECK(trackOf(rig, copy).inserts.size() == 1);
    CHECK(trackOf(rig, copy).inserts.front().id != model::InsertId{eq});
}

TEST_CASE("a master insert's editor stays open after a project change and the track list describes it") {
    ProjectRig rig;
    const TrackListModel tracks(*rig.controller, rig.registry);
    const std::string limiter = rig.run("insert.add", {{"track", "master"}, {"type", "limiter"}}).at("id");
    rig.run("insert.edit", {{"insert", limiter}});
    rig.run("track.addAudio");
    rig.controller->flush();
    CHECK(rig.nav.editingInserts() == QStringList{qs(limiter)});

    const QVariantMap described = tracks.insert(qs(limiter));
    CHECK(described.value("trackName") == "Master");
    CHECK(described.value("type") == "limiter");
    CHECK(described.value("params").toMap().contains("ceiling"));

    rig.run("insert.remove", {{"insert", limiter}});
    rig.controller->flush();
    CHECK(rig.nav.editingInserts().isEmpty());
}

TEST_CASE("adding an insert opens its editor for a click, and leaves it closed for a script or an agent") {
    ProjectRig rig;
    const std::string vox = rig.run("track.addAudio").at("id");
    rig.registry.run("insert.add", {{"track", vox}, {"type", "delay"}}, ActionSource::Lua);
    rig.registry.run("insert.add", {{"track", vox}, {"type", "reverb"}}, ActionSource::Mcp);
    CHECK(rig.nav.editingInserts().isEmpty());
    const std::string limiter =
        rig.registry.run("insert.add", {{"track", vox}, {"type", "limiter"}}, ActionSource::Ui).at("id");
    CHECK(rig.nav.editingInserts() == QStringList{qs(limiter)});
    rig.registry.run("insert.closeEditor", {}, ActionSource::Lua);
    CHECK(rig.nav.editingInserts().isEmpty());
}

TEST_CASE("several insert editors stay open, each closes alone, and removing an insert closes its editor") {
    ProjectRig rig;
    const std::string vox = rig.run("track.addAudio").at("id");
    const std::string eq = rig.run("insert.add", {{"track", vox}, {"type", "eq"}}).at("id");
    const std::string comp = rig.run("insert.add", {{"track", vox}, {"type", "compressor"}}).at("id");
    const std::string verb = rig.run("insert.add", {{"track", vox}, {"type", "reverb"}}).at("id");
    rig.run("insert.closeEditor");
    rig.run("insert.edit", {{"insert", eq}});
    rig.run("insert.edit", {{"insert", comp}});
    rig.run("insert.edit", {{"insert", verb}});
    rig.run("insert.edit", {{"insert", eq}});
    CHECK(rig.nav.editingInserts() == QStringList{qs(comp), qs(verb), qs(eq)});
    CHECK(rig.nav.toJson().at("editingInserts") == Json{comp, verb, eq});

    rig.run("insert.closeEditor", {{"insert", comp}});
    CHECK(rig.nav.editingInserts() == QStringList{qs(verb), qs(eq)});

    rig.run("insert.remove", {{"insert", verb}});
    CHECK(processUntil([&] { return rig.nav.editingInserts() == QStringList{qs(eq)}; }));

    rig.run("insert.edit", {{"insert", comp}});
    rig.run("insert.closeEditor");
    CHECK(rig.nav.editingInserts().isEmpty());
}

TEST_CASE("stems and the mix play each track's inserts before its fader") {
    ProjectRig rig;
    const std::string vox = rig.run("track.addAudio", {{"name", "Vox"}}).at("id");
    writeConstant(rig.path("half.wav"), 48000, 0.25F);
    rig.run("clip.import", {{"track", vox}, {"path", rig.path("half.wav").string()}, {"at", "1.1.0"}});
    const std::string gain = rig.run("insert.add", {{"track", vox}, {"type", "compressor"}}).at("id");
    rig.run("insert.setParam", {{"insert", gain}, {"param", "threshold"}, {"value", 0}});
    rig.run("insert.setParam", {{"insert", gain}, {"param", "ratio"}, {"value", 1}});
    rig.run("insert.setParam", {{"insert", gain}, {"param", "makeup"}, {"value", 12}});
    rig.run("track.setGain", {{"track", vox}, {"db", -6}});

    rig.run("export.stems", {{"folder", rig.path("stems").string()}});
    rig.run("export.mix", {{"path", rig.path("mix.wav").string()}});
    const float expected = 0.25F * std::pow(10.0F, (12.0F - 6.0F) / 20.0F);
    CHECK(sampleAt(rig.path("stems") / "Vox.wav", 24000) == Approx(expected).margin(1e-3));
    CHECK(sampleAt(rig.path("mix.wav"), 24000) == Approx(expected).margin(1e-3));
}

TEST_CASE("an insert's number and switch params are automation params, and their lanes reach the engine") {
    ProjectRig rig;
    const std::string vox = rig.run("track.addAudio").at("id");
    const std::string eq = rig.run("insert.add", {{"track", vox}, {"type", "eq"}}).at("id");
    const model::Document& document = rig.controller->project().document();
    const auto params =
        automationParams(rig.registry, document, trackOf(rig, vox), rig.controller->instruments().insertPlugins());
    const auto gain = std::ranges::find(params, eq + ".peak2Gain", &AutomationParam::id);
    REQUIRE(gain != params.end());
    CHECK(gain->title == "Channel EQ Mid gain");
    CHECK(gain->maximum == 24.0);
    CHECK(std::ranges::find(params, eq + ".lowCutSlope", &AutomationParam::id) == params.end());

    rig.run("automation.addPoint", {{"track", vox}, {"param", eq + ".peak2Gain"}, {"tick", 0}, {"value", 6.0}});
    const auto lanes = toSession(document, rig.registry, {}).tracks.at(0).automation;
    REQUIRE(lanes.size() == 1);
    CHECK(lanes.front().target == engine::AutomationTarget::insert);
    CHECK(lanes.front().insert == eq);
    CHECK(lanes.front().param == 14);
}

TEST_CASE("the insert menu and the effect catalog list the amp, which adds with its defaults and takes a model") {
    ProjectRig rig;
    const std::vector<MenuChoice> choices = rig.registry.action("insert.add")->submenu();
    CHECK(std::ranges::any_of(choices, [](const MenuChoice& choice) { return choice.title == "Amp"; }));

    const QVariantList params = EffectCatalog::params(QStringLiteral("amp"));
    REQUIRE(params.size() == 9);
    CHECK(params.at(0).toMap().value("choices").toStringList() ==
          QStringList{QStringLiteral("British"), QStringLiteral("American"), QStringLiteral("Crunch")});
    CHECK(params.at(7).toMap().value("choices").toStringList().contains(QStringLiteral("1x12")));

    const std::string guitar = rig.run("track.addAudio").at("id");
    const Json added = rig.run("insert.add", {{"track", guitar}, {"type", "amp"}});
    CHECK(added.at("title") == "Amp");
    CHECK(added.at("params").at("gain") == 4.0);
    CHECK(added.at("params").at("cabinet") == 2.0);
    const std::string amp = added.at("id");
    CHECK(rig.run("insert.setParam", {{"insert", amp}, {"param", "model"}, {"value", "Crunch"}})
              .at("params")
              .at("model") == 2.0);
    CHECK(rig.run("insert.setParam", {{"param", amp + ".cabinet"}, {"value", "4x12"}}).at("params").at("cabinet") ==
          3.0);
    CHECK(rig.run("insert.setParam", {{"insert", amp}, {"param", "output"}, {"value", 40}}).at("params").at("output") ==
          12.0);

    rig.run("automation.addPoint", {{"track", guitar}, {"param", amp + ".gain"}, {"tick", 0}, {"value", 8.0}});
    const auto lanes = toSession(rig.controller->project().document(), rig.registry, {}).tracks.at(0).automation;
    REQUIRE(lanes.size() == 1);
    CHECK(lanes.front().insert == amp);
    CHECK(lanes.front().param == 1);
}

TEST_CASE("each standard effect adds by its type, takes a param and automates another") {
    struct Case {
        std::string type;
        std::string param;
        Json value;
        double expected;
        std::string automated;
        std::size_t automatedIndex;
    };
    const std::vector<Case> cases{{"gate", "threshold", -30, -30.0, "release", 4},
                                  {"filter", "slope", "24 dB/oct", 1.0, "cutoff", 1},
                                  {"saturation", "character", "Tube", 2.0, "drive", 0},
                                  {"chorus", "rate", 2, 2.0, "mix", 4},
                                  {"utility", "invertLeft", 1, 1.0, "width", 1}};
    for (const Case& tested : cases) {
        INFO(tested.type);
        ProjectRig rig;
        const std::string vox = rig.run("track.addAudio").at("id");
        const std::string id = rig.run("insert.add", {{"track", vox}, {"type", tested.type}}).at("id");
        CHECK(rig.run("insert.setParam", {{"param", id + "." + tested.param}, {"value", tested.value}})
                  .at("params")
                  .at(tested.param) == tested.expected);
        rig.run("automation.addPoint",
                {{"track", vox}, {"param", id + "." + tested.automated}, {"tick", 0}, {"value", 30.0}});
        const auto lanes = toSession(rig.controller->project().document(), rig.registry, {}).tracks.at(0).automation;
        REQUIRE(lanes.size() == 1);
        CHECK(lanes.front().insert == id);
        CHECK(lanes.front().param == tested.automatedIndex);
    }
}
