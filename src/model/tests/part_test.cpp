#include "emerick/model/part.hpp"

#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
#include <vector>

#include "emerick/model/json.hpp"
#include "emerick/model/project.hpp"

using namespace emerick::model;
using emerick::core::PartSync;

namespace {

std::vector<Marker> sampleParts() {
    return {Marker{.name = "Calm", .at = 0, .length = 3840, .role = PartRole::loop},
            Marker{.name = "Fill", .at = 3840, .length = 3840, .role = PartRole::fill},
            Marker{.name = "Fight", .at = 7680, .length = 7680, .role = PartRole::loop},
            Marker{.name = "Point", .at = 20000}};
}

}  // namespace

TEST_CASE("an event takes the trigger from the playing part first, else the one from any part") {
    auto markers = sampleParts();
    const MarkerId calm = markers[0].id;
    const MarkerId fight = markers[2].id;
    markers = *withTrigger(markers, fight, {.event = "combat", .from = calm, .when = PartSync::beat});
    markers = *withTrigger(markers, calm, {.event = "combat"});

    const auto fromCalm = partForEvent(markers, "combat", calm);
    REQUIRE(fromCalm);
    CHECK(fromCalm->to->id == fight);
    CHECK(fromCalm->trigger->when == PartSync::beat);
    CHECK(partForEvent(markers, "combat", fight)->to->id == calm);
    CHECK(partForEvent(markers, "combat", std::nullopt)->to->id == calm);
    CHECK_FALSE(partForEvent(markers, "peace", calm));
}

TEST_CASE("a trigger replaces its part's trigger for the same source, and each source leads to one part") {
    auto markers = sampleParts();
    const MarkerId calm = markers[0].id;
    const MarkerId fill = markers[1].id;
    const MarkerId fight = markers[2].id;
    markers = *withTrigger(markers, fight, {.event = "combat", .from = calm});
    markers = *withTrigger(markers, fight, {.event = "combat", .from = calm, .when = PartSync::end, .via = fill});
    REQUIRE(markers[2].triggers.size() == 1);
    CHECK(markers[2].triggers[0].via == fill);

    CHECK_FALSE(withTrigger(markers, calm, {.event = "combat", .from = calm}));
    CHECK(withTrigger(markers, calm, {.event = "combat", .from = fight}));
    CHECK_FALSE(withTrigger(markers, markers[3].id, {.event = "combat"}));
    CHECK_FALSE(withTrigger(markers, calm, {.event = "combat", .via = markers[3].id}));
    CHECK_FALSE(withTrigger(markers, calm, {.event = ""}));

    markers = withoutTrigger(markers, fight, "combat", calm);
    CHECK(markers[2].triggers.empty());
}

TEST_CASE("triggers stay between parts when a part goes away or becomes a point") {
    Project project;
    auto markers = sampleParts();
    const MarkerId calm = markers[0].id;
    const MarkerId fill = markers[1].id;
    markers = *withTrigger(markers, markers[2].id, {.event = "combat", .from = calm});
    markers = *withTrigger(markers, markers[2].id, {.event = "rescue", .via = fill});
    markers = *withTrigger(markers, calm, {.event = "peace"});
    project.setMarkers(markers, "Parts");

    auto edited = project.document().markers;
    std::erase_if(edited, [&](const Marker& marker) { return marker.id == fill; });
    setPartLength(edited.front(), 0);
    project.setMarkers(edited, "Edit");

    const Marker& fight = project.document().markers[1];
    REQUIRE(fight.triggers.size() == 1);
    CHECK(fight.triggers[0].event == "rescue");
    CHECK_FALSE(fight.triggers[0].via);
    CHECK(project.document().markers[0].triggers.empty());
}

TEST_CASE("part triggers round trip, and an unknown timing fails the load") {
    Document document;
    document.markers = sampleParts();
    document.markers = *withTrigger(
        document.markers, document.markers[2].id,
        {.event = "combat", .from = document.markers[0].id, .when = PartSync::end, .via = document.markers[1].id});
    CHECK(documentFromJson(toJson(document)).markers == document.markers);

    auto json = toJson(document);
    json["markers"][2]["triggers"][0]["when"] = "soon";
    CHECK_THROWS_AS(documentFromJson(json), std::runtime_error);
}
