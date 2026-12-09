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

TEST_CASE("follow actions replace the one to the same part, stay between parts and round trip") {
    Document document;
    document.markers = sampleParts();
    const MarkerId calm = document.markers[0].id;
    const MarkerId fill = document.markers[1].id;
    const MarkerId fight = document.markers[2].id;
    document.markers = *withFollow(document.markers, calm, {.to = fight, .chance = 3, .via = fill});
    document.markers = *withFollow(document.markers, calm, {.to = fight, .chance = 5});
    document.markers = *withFollow(document.markers, calm, {.to = calm, .chance = 0});
    REQUIRE(document.markers[0].follows.size() == 2);
    CHECK(document.markers[0].follows[0] == PartFollow{.to = fight, .chance = 5, .via = std::nullopt});

    CHECK_FALSE(withFollow(document.markers, calm, {.to = document.markers[3].id}));
    CHECK_FALSE(withFollow(document.markers, document.markers[3].id, {.to = calm}));
    CHECK_FALSE(withFollow(document.markers, calm, {.to = fight, .via = document.markers[3].id}));

    CHECK(documentFromJson(toJson(document)).markers == document.markers);
    CHECK(withoutFollow(document.markers, calm, fight)[0].follows.size() == 1);
}

TEST_CASE("an old project file loads its parts with no follow actions") {
    Document document;
    document.markers = sampleParts();
    auto json = toJson(document);
    for (auto& marker : json["markers"]) {
        marker.erase("follows");
    }
    const Document loaded = documentFromJson(json);
    CHECK(loaded.markers == document.markers);
    CHECK(loaded.markers[0].follows.empty());
}

TEST_CASE("follow actions that point at a part that goes away or becomes a point are dropped") {
    Project project;
    auto markers = sampleParts();
    const MarkerId calm = markers[0].id;
    const MarkerId fill = markers[1].id;
    const MarkerId fight = markers[2].id;
    markers = *withFollow(markers, calm, {.to = fight, .via = fill});
    markers = *withFollow(markers, fight, {.to = calm});
    markers = *withFollow(markers, fill, {.to = calm});
    project.setMarkers(markers, "Parts");

    auto edited = project.document().markers;
    std::erase_if(edited, [&](const Marker& marker) { return marker.id == fill; });
    project.setMarkers(edited, "Edit");
    REQUIRE(project.document().markers[0].follows.size() == 1);
    CHECK_FALSE(project.document().markers[0].follows[0].via);
    CHECK(project.document().markers[1].follows.size() == 1);

    edited = project.document().markers;
    setPartLength(edited[1], 0);
    project.setMarkers(edited, "Edit");
    CHECK(project.document().markers[0].follows.empty());
    CHECK(project.document().markers[1].follows.empty());
}

TEST_CASE("a follow action counts as reaching its part, and a loop with one is no dead end") {
    Document document;
    document.markers = sampleParts();
    const MarkerId calm = document.markers[0].id;
    const MarkerId fight = document.markers[2].id;
    const auto kinds = [&] {
        std::vector<PartIssueKind> found;
        for (const PartIssue& issue : partIssues(document)) {
            if (issue.kind == PartIssueKind::unreachable || issue.kind == PartIssueKind::deadEnd) {
                found.push_back(issue.kind);
            }
        }
        return found;
    };
    CHECK(kinds() == std::vector{PartIssueKind::unreachable, PartIssueKind::unreachable, PartIssueKind::deadEnd,
                                 PartIssueKind::deadEnd});

    document.markers = *withFollow(document.markers, calm, {.to = fight, .chance = 0});
    CHECK(kinds().size() == 4);

    document.markers = *withFollow(document.markers, calm, {.to = fight, .chance = 2});
    document.markers = *withFollow(document.markers, fight, {.to = calm});
    CHECK(kinds() == std::vector{PartIssueKind::unreachable});
}
