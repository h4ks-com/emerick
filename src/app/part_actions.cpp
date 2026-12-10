#include <algorithm>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/view_actions.hpp"
#include "emerick/core/part_sync.hpp"
#include "emerick/model/json.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

namespace {

// The marker menu names its marker as marker.
std::string partKey(const Json& params) { return params.contains("part") ? "part" : "marker"; }

const model::Marker& partParam(const ProjectController& controller, const Json& params, const std::string& key) {
    const auto idOrName = param<std::string>(params, key);
    return findPartByIdOrName(controller.project().document(), idOrName);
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

Json followsState(const ProjectController& controller, const model::MarkerId& part) {
    const model::Marker* marker = model::findMarker(controller.project().document(), part);
    return {{"part", part.value}, {"follows", model::toJson(marker->follows)}};
}

Json partProperty() { return {{"type", "string"}, {"description", "a part's marker id or name"}}; }

}  // namespace

void registerPartActions(Registry& registry, ProjectController& controller) {
    registry.addStateProvider("parts", [&controller] { return partsState(controller); });
    registry.addAction(
        {.id = kPlayPartKeys.id,
         .title = kPlayPartKeys.title,
         .description = "Plays a part of a dynamic song: now while stopped, else at the next beat, bar or part end, "
                        "optionally through another part such as a fill. A loop part repeats until the next change.",
         .aliases = {"queue part", "switch part", "go to part"},
         .category = "Parts",
         .appliesTo =
             [&controller](const Json& params) {
                 const auto id = optionalParam<std::string>(params, partKey(params)).value_or("");
                 return model::isPart(controller.project().document().markers, model::MarkerId{id});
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
                 controller.playPart(part, partChange(part, syncParam(params), via));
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
        {.id = "part.addFollow",
         .title = "Add part follow action",
         .description = "Makes the part play another part on its own when it reaches its end and no change waits. A "
                        "part draws one of its follow actions at random in proportion to chance (default 1, a chance "
                        "of 0 leaves the action out of the draw), and plays the part to, through a via part such as "
                        "a fill. A change that waits wins. It replaces the part's follow action to the same part.",
         .aliases = {"add follow action", "random next part", "endless play"},
         .category = "Parts",
         .schema = {{"required", {"to"}},
                    {"properties",
                     {{"part", partProperty()},
                      {"to", partProperty()},
                      {"chance", {{"type", "integer"}, {"minimum", 0}}},
                      {"via", partProperty()}}}},
         .run = [&controller](const Json& params) {
             const model::MarkerId part = partParam(controller, params, partKey(params)).id;
             auto markers = model::withFollow(controller.project().document().markers, part,
                                              {.to = partParam(controller, params, "to").id,
                                               .chance = optionalParam<std::uint32_t>(params, "chance").value_or(1),
                                               .via = optionalPartParam(controller, params, "via")});
             if (!markers) {
                 throw AppError(markers.error());
             }
             controller.project().setMarkers(*std::move(markers), "Add Part Follow Action");
             return followsState(controller, part);
         }});
    registry.addAction(
        {.id = "part.removeFollow",
         .title = "Remove part follow action",
         .description = "Removes the part's follow action to the part to.",
         .category = "Parts",
         .schema = {{"required", {"to"}}, {"properties", {{"part", partProperty()}, {"to", partProperty()}}}},
         .run = [&controller](const Json& params) {
             const model::MarkerId part = partParam(controller, params, partKey(params)).id;
             controller.project().setMarkers(model::withoutFollow(controller.project().document().markers, part,
                                                                  partParam(controller, params, "to").id),
                                             "Remove Part Follow Action");
             return followsState(controller, part);
         }});
    registry.addAction(
        {.id = kPartEventKeys.id,
         .title = kPartEventKeys.title,
         .description = "Sends a game event: the trigger for it from the playing part, else from any part, moves "
                        "playback to its part. An event with no trigger, or one leading to the part that already "
                        "plays, changes nothing, and moved says which happened.",
         .aliases = {"game event", "trigger part"},
         .category = "Parts",
         .schema = {{"properties", {{"event", {{"type", "string"}}}}}},
         .run = [&controller](const Json& params) {
             const model::Document& document = controller.project().document();
             const model::Marker* playing = partAt(document, controller.positionTicks());
             const bool wasPlaying = controller.playing();
             const auto event = param<std::string>(params, "event");
             const model::EventMove eventMove =
                 model::moveForEvent(document.markers, event, playing, wasPlaying && !controller.queuedPart());
             const auto& move = eventMove.move;
             const std::string from = wasPlaying && playing != nullptr ? " from " + playing->name : "";
             std::string message = "No trigger for " + event + from;
             if (eventMove.stays) {
                 message = "Already playing " + move->to->name;
             } else if (move) {
                 message = (wasPlaying ? "Playing " + move->to->name + " next" : "Playing " + move->to->name);
             }
             if (const model::PartMove* moving = eventMove.moves()) {
                 controller.playPart(*moving->to, partChange(document, *moving));
             }
             Json state = partsState(controller);
             state["moved"] = eventMove.moves() != nullptr;
             state["message"] = message;
             return state;
         }});
}

}  // namespace emerick::app
