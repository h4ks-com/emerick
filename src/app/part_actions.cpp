#include <algorithm>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/core/part_sync.hpp"
#include "emerick/model/json.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

namespace {

// The marker menu names its marker as marker.
std::string partKey(const Json& params) { return params.contains("part") ? "part" : "marker"; }

const model::Marker& partParam(const ProjectController& controller, const Json& params, const std::string& key) {
    const auto idOrName = param<std::string>(params, key);
    const model::Marker& found = findByIdOrName(controller.project().document().markers, idOrName, "part");
    if (found.length == 0) {
        throw AppError(found.name + " has no length, make it a part with marker.setLength");
    }
    return found;
}

std::optional<model::MarkerId> optionalPartParam(const ProjectController& controller, const Json& params,
                                                 const std::string& key) {
    if (!params.contains(key) || params.at(key).is_null()) {
        return std::nullopt;
    }
    return partParam(controller, params, key).id;
}

std::vector<std::string_view> syncIds() {
    return core::kPartSyncs | std::views::transform(&core::PartSyncName::id) | std::ranges::to<std::vector>();
}

core::PartSync syncParam(const Json& params) {
    const auto sync = model::partSyncFromId(optionalParam<std::string>(params, "when").value_or("bar"));
    if (!sync) {
        throw AppError("when must be one of " + Json(syncIds()).dump());
    }
    return *sync;
}

Json triggersState(const ProjectController& controller, const model::MarkerId& part) {
    const model::Marker* marker = model::findMarker(controller.project().document(), part);
    return {{"part", part.value}, {"triggers", model::toJson(marker->triggers)}};
}

Json partProperty() { return {{"type", "string"}, {"description", "a part's marker id or name"}}; }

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
                     {{"part", partProperty()},
                      {"when", {{"type", "string"}, {"enum", syncIds()}}},
                      {"via", partProperty()}}}},
         .run =
             [&controller](const Json& params) {
                 const std::string key = partKey(params);
                 const model::Marker& part = partParam(controller, params, key);
                 const model::Marker* via = params.contains("via") ? &partParam(controller, params, "via") : nullptr;
                 controller.playPart(part, syncParam(params), via);
                 return partsState(controller);
             },
         .menus = {kMarkerContextMenu}});
    registry.addAction({.id = "part.addTrigger",
                        .title = "Add part trigger",
                        .description =
                            "Makes a game event move playback to the part: while the part from plays, or from any part "
                            "without from, at the given timing and optionally through a via part such as a fill. It "
                            "replaces the part's trigger for the same event and from.",
                        .aliases = {"add transition", "part rule"},
                        .category = "Parts",
                        .schema = {{"properties",
                                    {{"part", partProperty()},
                                     {"event", {{"type", "string"}}},
                                     {"from", partProperty()},
                                     {"when", {{"type", "string"}, {"enum", syncIds()}}},
                                     {"via", partProperty()}}}},
                        .run = [&controller](const Json& params) {
                            const model::MarkerId part = partParam(controller, params, partKey(params)).id;
                            auto markers = model::withTrigger(controller.project().document().markers, part,
                                                              {.event = param<std::string>(params, "event"),
                                                               .from = optionalPartParam(controller, params, "from"),
                                                               .when = syncParam(params),
                                                               .via = optionalPartParam(controller, params, "via")});
                            if (!markers) {
                                throw AppError(markers.error());
                            }
                            controller.project().setMarkers(*std::move(markers), "Add Part Trigger");
                            return triggersState(controller, part);
                        }});
    registry.addAction(
        {.id = "part.removeTrigger",
         .title = "Remove part trigger",
         .description = "Removes the part's trigger for the event, from the part from or, without from, from any part.",
         .category = "Parts",
         .schema = {{"properties",
                     {{"part", partProperty()}, {"event", {{"type", "string"}}}, {"from", partProperty()}}}},
         .run = [&controller](const Json& params) {
             const model::MarkerId part = partParam(controller, params, partKey(params)).id;
             controller.project().setMarkers(model::withoutTrigger(controller.project().document().markers, part,
                                                                   param<std::string>(params, "event"),
                                                                   optionalPartParam(controller, params, "from")),
                                             "Remove Part Trigger");
             return triggersState(controller, part);
         }});
    registry.addAction(
        {.id = "part.event",
         .title = "Send part event",
         .description = "Sends a game event: the trigger for it from the playing part, else from any part, moves "
                        "playback to its part. An event with no trigger, or one leading to the part that already "
                        "plays, changes nothing, and moved says which happened.",
         .aliases = {"game event", "trigger part"},
         .category = "Parts",
         .schema = {{"properties", {{"event", {{"type", "string"}}}}}},
         .run = [&controller](const Json& params) {
             const model::Document& document = controller.project().document();
             const model::Marker* playing = partAt(document, controller.positionTicks());
             const auto move = model::partForEvent(document.markers, param<std::string>(params, "event"),
                                                   playing == nullptr ? std::nullopt : std::optional{playing->id});
             const bool stays = move && playing != nullptr && move->to->id == playing->id && controller.playing() &&
                                !controller.queuedPart();
             const bool wasPlaying = controller.playing();
             const auto event = param<std::string>(params, "event");
             const std::string from = wasPlaying && playing != nullptr ? " from " + playing->name : "";
             std::string message = "No trigger for " + event + from;
             if (stays) {
                 message = "Already playing " + move->to->name;
             } else if (move) {
                 message = (wasPlaying ? "Playing " + move->to->name + " next" : "Playing " + move->to->name);
             }
             if (move && !stays) {
                 const model::Marker* via =
                     move->trigger->via ? model::findMarker(document, *move->trigger->via) : nullptr;
                 controller.playPart(*move->to, move->trigger->when, via);
             }
             Json state = partsState(controller);
             state["moved"] = move && !stays;
             state["message"] = message;
             return state;
         }});
}

}  // namespace emerick::app
