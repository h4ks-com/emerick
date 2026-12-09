#include <algorithm>
#include <array>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/core/lookup.hpp"

namespace emerick::app {

namespace {

struct PartSyncName {
    engine::PartSync sync;
    std::string_view id;
};

constexpr std::array kPartSyncs{PartSyncName{engine::PartSync::now, "now"},
                                PartSyncName{engine::PartSync::beat, "beat"},
                                PartSyncName{engine::PartSync::bar, "bar"}, PartSyncName{engine::PartSync::end, "end"}};

// The marker menu names its marker as marker.
std::string partKey(const Json& params) { return params.contains("part") ? "part" : "marker"; }

const model::Marker& partParam(const ProjectController& controller, const Json& params, const std::string& key) {
    const model::Marker& found =
        findByIdOrName(controller.project().document().markers, param<std::string>(params, key), "part");
    if (found.length == 0) {
        throw AppError(found.name + " has no length, make it a part with marker.setLength");
    }
    return found;
}

std::vector<std::string_view> syncIds() {
    return kPartSyncs | std::views::transform(&PartSyncName::id) | std::ranges::to<std::vector>();
}

engine::PartSync syncParam(const Json& params) {
    const auto id = optionalParam<std::string>(params, "when").value_or("bar");
    const auto* found = core::findEntry(kPartSyncs, id, &PartSyncName::id);
    if (found == nullptr) {
        throw AppError("when must be one of " + Json(syncIds()).dump());
    }
    return found->sync;
}

// The part the playhead is in; a part that starts later wins, so a fill inside a longer part reads as the fill.
const model::Marker* partAt(const model::Document& document, core::Ticks at) {
    const auto holds = [&](const model::Marker& marker) {
        return marker.length > 0 && marker.at <= at && at < marker.at + marker.length;
    };
    const auto found = std::ranges::find_if(document.markers | std::views::reverse, holds);
    return found == std::ranges::rend(document.markers) ? nullptr : &*found;
}

Json partsState(const ProjectController& controller) {
    const model::Document& document = controller.project().document();
    const model::Marker* playing = partAt(document, controller.positionTicks());
    const auto queued = controller.queuedPart();
    const auto at = controller.engine().pendingPartChange();
    return {{"playing", playing == nullptr ? Json(nullptr) : Json(playing->id.value)},
            {"queued",
             queued && at ? Json{{"part", queued->value}, {"at", positionState(*at, document.tempo)}} : Json(nullptr)}};
}

}  // namespace

void registerPartActions(Registry& registry, ProjectController& controller) {
    registry.addStateProvider("parts", [&controller] { return partsState(controller); });
    registry.addAction(
        {.id = "part.play",
         .title = "Play part",
         .description = "Plays a part of a dynamic song: now while stopped, else at the next beat, bar or part end, "
                        "optionally through another part such as a fill. A loop part repeats until the next change.",
         .aliases = {"queue part", "switch part", "go to part"},
         .category = "Parts",
         .appliesTo =
             [&controller](const Json& params) {
                 const auto& markers = controller.project().document().markers;
                 const auto id = optionalParam<std::string>(params, partKey(params)).value_or("");
                 const auto found =
                     std::ranges::find(markers, id, [](const model::Marker& marker) { return marker.id.value; });
                 return found != markers.end() && found->length > 0;
             },
         .schema = {{"properties",
                     {{"part", {{"type", "string"}}},
                      {"when", {{"type", "string"}, {"enum", syncIds()}}},
                      {"via", {{"type", "string"}}}}}},
         .run =
             [&controller](const Json& params) {
                 const model::Marker& part = partParam(controller, params, partKey(params));
                 const model::Marker* via = params.contains("via") ? &partParam(controller, params, "via") : nullptr;
                 controller.playPart(part, syncParam(params), via);
                 return partsState(controller);
             },
         .menus = {kMarkerContextMenu}});
}

}  // namespace emerick::app
