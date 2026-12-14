#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/automation_params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/view_actions.hpp"
#include "emerick/model/automation.hpp"

namespace emerick::app {

namespace {

constexpr const char* kGameCategory = "Game parameters";
constexpr const char* kLaneCategory = "Param lanes";

Json gameParamJson(const ProjectController& controller, const model::GameParam& game) {
    return {{"id", game.id.value},
            {"name", game.name},
            {"min", game.min},
            {"max", game.max},
            {"default", game.defaultValue},
            {"value", controller.gameValue(game)}};
}

Json gameParamsJson(const ProjectController& controller) {
    return controller.project().document().gameParams |
           std::views::transform([&](const model::GameParam& game) { return gameParamJson(controller, game); }) |
           std::ranges::to<Json::array_t>();
}

model::GameParam gameParamNamed(const ProjectController& controller, const Json& params, const std::string& key) {
    return findByIdOrName(controller.project().document().gameParams, param<std::string>(params, key),
                          "game parameter");
}

void checkGameParam(const std::vector<model::GameParam>& others, const model::GameParam& game) {
    if (game.name.empty()) {
        throw AppError("name the game parameter");
    }
    if (std::ranges::any_of(others, [&](const model::GameParam& other) { return other.name == game.name; })) {
        throw AppError("a game parameter named " + game.name + " exists, pick another name");
    }
    if (!std::isfinite(game.min) || !std::isfinite(game.max) || !(game.min < game.max)) {
        throw AppError("min must be below max");
    }
    if (game.defaultValue < game.min || game.defaultValue > game.max) {
        throw AppError(std::format("default must be from {} to {}", game.min, game.max));
    }
}

std::vector<model::GameParam> withoutParam(const std::vector<model::GameParam>& params, const model::GameParamId& id) {
    return params | std::views::filter([&](const model::GameParam& game) { return game.id != id; }) |
           std::ranges::to<std::vector>();
}

Json laneJson(const model::TrackId& track, const model::ParamLane& lane) {
    return {{"track", track.value},
            {"gameParam", lane.gameParam.value},
            {"param", lane.param},
            {"points", lane.points | std::views::transform([](const model::ParamLanePoint& point) {
                           return Json{{"id", point.id.value},
                                       {"at", point.at},
                                       {"value", point.value},
                                       {"curve", core::automationCurveId(point.curve)}};
                       }) | std::ranges::to<Json::array_t>()}};
}

model::ParamLanePoint pointOf(const model::GameParam& game, const AutomationParam& target, const Json& entry) {
    return {.id = model::AutomationPointId::make(),
            .at = checkedGameValue(game, "at", param<double>(entry, "at")),
            .value = checkedValue(target, param<double>(entry, "value")),
            .curve = curveParam(entry).value_or(core::AutomationCurve::linear)};
}

Json laneResult(const ProjectController& controller, const model::TrackId& track, const model::GameParamId& game,
                const std::string& target) {
    const model::ParamLane& lane = *model::findParamLane(*controller.project().track(track), game, target);
    return laneJson(track, lane);
}

struct PointRef {
    model::TrackId track;
    model::GameParamId gameParam;
    std::string param;
};

PointRef findPoint(const model::Document& document, const std::string& id) {
    for (const model::Track& track : document.tracks) {
        for (const model::ParamLane& lane : track.paramLanes) {
            if (std::ranges::contains(lane.points, id,
                                      [](const model::ParamLanePoint& point) { return point.id.value; })) {
                return {track.id, lane.gameParam, lane.param};
            }
        }
    }
    throw AppError("no param lane point " + id);
}

void registerGameParams(Registry& registry, ProjectController& controller) {
    registry.addStateProvider("gameParams", [&controller] { return Json{{"gameParams", gameParamsJson(controller)}}; });
    registry.addAction(
        {.id = "gameParam.add",
         .title = "Add game parameter",
         .description = "Adds a named value the game sets, such as danger, with its range min to max (default 0 to 1) "
                        "and the value it starts at (default min). Param lanes over it set mix parameters from it.",
         .aliases = {"new game parameter", "rtpc"},
         .keywords = {"danger", "intensity", "fmod"},
         .category = kGameCategory,
         .schema = {{"required", {"name"}},
                    {"properties",
                     {{"name", {{"type", "string"}}},
                      {"min", {{"type", "number"}}},
                      {"max", {{"type", "number"}}},
                      {"default", {{"type", "number"}}}}}},
         .run =
             [&controller](const Json& params) {
                 const double min = optionalParam<double>(params, "min").value_or(0.0);
                 model::GameParam added{.name = param<std::string>(params, "name"),
                                        .min = min,
                                        .max = optionalParam<double>(params, "max").value_or(1.0),
                                        .defaultValue = optionalParam<double>(params, "default").value_or(min)};
                 std::vector<model::GameParam> all = controller.project().document().gameParams;
                 checkGameParam(all, added);
                 all.push_back(added);
                 controller.project().setGameParams(std::move(all), "add game parameter");
                 return gameParamJson(controller, added);
             },
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "gameParam.edit",
         .title = "Edit game parameter",
         .description = "Renames a game parameter, or changes its range or the value it starts at.",
         .category = kGameCategory,
         .schema = {{"required", {"param"}},
                    {"properties",
                     {{"param", {{"type", "string"}, {"description", "a game parameter's id or name"}}},
                      {"name", {{"type", "string"}}},
                      {"min", {{"type", "number"}}},
                      {"max", {{"type", "number"}}},
                      {"default", {{"type", "number"}}}}}},
         .run =
             [&controller](const Json& params) {
                 model::GameParam edited = gameParamNamed(controller, params, "param");
                 edited.name = optionalParam<std::string>(params, "name").value_or(edited.name);
                 edited.min = optionalParam<double>(params, "min").value_or(edited.min);
                 edited.max = optionalParam<double>(params, "max").value_or(edited.max);
                 edited.defaultValue = optionalParam<double>(params, "default").value_or(edited.defaultValue);
                 checkGameParam(withoutParam(controller.project().document().gameParams, edited.id), edited);
                 std::vector<model::GameParam> all = controller.project().document().gameParams;
                 *std::ranges::find(all, edited.id, &model::GameParam::id) = edited;
                 controller.project().setGameParams(std::move(all), "edit game parameter");
                 return gameParamJson(controller, edited);
             },
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "gameParam.remove",
         .title = "Remove game parameter",
         .description = "Removes a game parameter with every param lane over it.",
         .category = kGameCategory,
         .schema = {{"required", {"param"}},
                    {"properties",
                     {{"param", {{"type", "string"}, {"description", "a game parameter's id or name"}}}}}},
         .run =
             [&controller](const Json& params) {
                 const model::GameParam removed = gameParamNamed(controller, params, "param");
                 model::Project& project = controller.project();
                 project.group("remove game parameter", [&] {
                     for (const model::Track& track : std::vector(project.document().tracks)) {
                         if (std::ranges::contains(track.paramLanes, removed.id, &model::ParamLane::gameParam)) {
                             project.editTrack(track.id, "remove game parameter", [&](model::Track& edited) {
                                 std::erase_if(edited.paramLanes, [&](const model::ParamLane& lane) {
                                     return lane.gameParam == removed.id;
                                 });
                             });
                         }
                     }
                     project.setGameParams(withoutParam(project.document().gameParams, removed.id),
                                           "remove game parameter");
                 });
                 return Json{{"removed", removed.id.value}, {"gameParams", gameParamsJson(controller)}};
             },
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = kSetGameParamKeys.id,
         .title = kSetGameParamKeys.title,
         .description = "Sets the live value of a game parameter within its range. Every param lane over it moves its "
                        "target to the lane's curve at the value, easing over a few tens of milliseconds.",
         .aliases = {"game value", "set rtpc"},
         .keywords = {"danger", "intensity", "fmod"},
         .category = kGameCategory,
         .schema = {{"required", {"param", "value"}},
                    {"properties",
                     {{"param", {{"type", "string"}, {"description", "a game parameter's id or name"}}},
                      {"value", {{"type", "number"}}}}}},
         .run = [&controller](const Json& params) {
             const model::GameParam game = gameParamNamed(controller, params, "param");
             controller.setGameValue(game, checkedGameValue(game, "value", param<double>(params, "value")));
             return gameParamJson(controller, game);
         }});
}

void registerParamLanes(Registry& registry, ProjectController& controller, Nav& nav) {
    const Json gameProperty{{"type", "string"}, {"description", "a game parameter's id or name"}};
    const Json curveProperty{{"type", "string"}, {"enum", {"linear", "hold", "smooth"}}};
    registry.addAction(
        {.id = "paramLane.add",
         .title = "Add param lane",
         .description = "Adds a lane that sets the param of the track from the value of the game parameter: its "
                        "points, {at, value, curve}, give the target value at each game value. The lane plays after "
                        "the track's time lanes, so it overrides them on the same param.",
         .aliases = {"game lane", "map game parameter"},
         .category = kLaneCategory,
         .schema = {{"required", {"gameParam", "param"}},
                    {"properties",
                     {{"track", {{"type", "string"}}},
                      {"gameParam", gameProperty},
                      {"param", {{"type", "string"}}},
                      {"points", {{"type", "array"}}}}}},
         .run =
             [&registry, &controller, &nav](const Json& params) {
                 const LaneRef target = targetLane(registry, controller, nav, params);
                 const model::GameParam game = gameParamNamed(controller, params, "gameParam");
                 if (model::findParamLane(*controller.project().track(target.track), game.id, target.param.id) !=
                     nullptr) {
                     throw AppError("the track has a param lane for " + game.name + " and " + target.param.id);
                 }
                 const Json entries = params.value("points", Json::array());
                 if (!entries.is_array()) {
                     throw AppError("give points as a list of {at, value, curve}");
                 }
                 model::ParamLane lane{.gameParam = game.id,
                                       .param = target.param.id,
                                       .points = entries | std::views::transform([&](const Json& entry) {
                                                     return pointOf(game, target.param, entry);
                                                 }) |
                                                 std::ranges::to<std::vector>()};
                 model::sortPoints(lane);
                 editTrack(controller, target.track, "add param lane",
                           [&](model::Track& edited) { edited.paramLanes.push_back(lane); });
                 return laneResult(controller, target.track, game.id, target.param.id);
             },
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "paramLane.remove",
         .title = "Remove param lane",
         .description = "Removes the lane that sets the param of the track from the game parameter.",
         .category = kLaneCategory,
         .schema = {{"required", {"gameParam", "param"}},
                    {"properties",
                     {{"track", {{"type", "string"}}}, {"gameParam", gameProperty}, {"param", {{"type", "string"}}}}}},
         .run =
             [&controller, &nav](const Json& params) {
                 const model::TrackId track = targetTrack(controller, nav, params);
                 const model::GameParam game = gameParamNamed(controller, params, "gameParam");
                 const auto target = param<std::string>(params, "param");
                 if (model::findParamLane(*controller.project().track(track), game.id, target) == nullptr) {
                     throw AppError("the track has no param lane for " + game.name + " and " + target);
                 }
                 editTrack(controller, track, "remove param lane", [&](model::Track& edited) {
                     std::erase_if(edited.paramLanes, [&](const model::ParamLane& lane) {
                         return lane.gameParam == game.id && lane.param == target;
                     });
                 });
                 return Json{{"track", track.value}, {"gameParam", game.id.value}, {"param", target}};
             },
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "paramLane.addPoint",
         .title = "Add param lane point",
         .description = "Adds a point at the game value at with the target value, to the lane of the param and the "
                        "game parameter, which it adds when the track has none. The curve shapes the segment to the "
                        "next point: linear, hold or smooth.",
         .aliases = {"game lane point"},
         .category = kLaneCategory,
         .schema = {{"required", {"gameParam", "param", "at", "value"}},
                    {"properties",
                     {{"track", {{"type", "string"}}},
                      {"gameParam", gameProperty},
                      {"param", {{"type", "string"}}},
                      {"at", {{"type", "number"}}},
                      {"value", {{"type", "number"}}},
                      {"curve", curveProperty}}}},
         .run =
             [&registry, &controller, &nav](const Json& params) {
                 const LaneRef target = targetLane(registry, controller, nav, params);
                 const model::GameParam game = gameParamNamed(controller, params, "gameParam");
                 const model::ParamLanePoint point = pointOf(game, target.param, params);
                 editTrack(controller, target.track, "add param lane point", [&](model::Track& edited) {
                     if (model::findParamLane(edited, game.id, target.param.id) == nullptr) {
                         edited.paramLanes.push_back({.gameParam = game.id, .param = target.param.id, .points = {}});
                     }
                     model::ParamLane& lane = *model::findParamLane(edited, game.id, target.param.id);
                     lane.points.push_back(point);
                     model::sortPoints(lane);
                 });
                 Json result = laneResult(controller, target.track, game.id, target.param.id);
                 result["point"] = point.id.value;
                 return result;
             },
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "paramLane.setPoint",
         .title = "Edit param lane point",
         .description = "Moves a param lane point to another game value at, gives it another target value, or sets "
                        "the curve from it to the next point.",
         .category = kLaneCategory,
         .schema = {{"required", {"point"}},
                    {"properties",
                     {{"point", {{"type", "string"}}},
                      {"at", {{"type", "number"}}},
                      {"value", {{"type", "number"}}},
                      {"curve", curveProperty}}}},
         .run =
             [&registry, &controller](const Json& params) {
                 const model::Document& document = controller.project().document();
                 const PointRef ref = findPoint(document, param<std::string>(params, "point"));
                 const model::GameParam& game =
                     findByIdOrName(document.gameParams, ref.gameParam.value, "game parameter");
                 const auto target = automationParam(registry, document, *controller.project().track(ref.track),
                                                     controller.instruments().insertPlugins(), ref.param);
                 if (!target) {
                     throw AppError("the track cannot automate " + ref.param + " now");
                 }
                 const auto at = optionalParam<double>(params, "at");
                 const auto value = optionalParam<double>(params, "value");
                 const auto curve = curveParam(params);
                 editTrack(controller, ref.track, "edit param lane point", [&](model::Track& edited) {
                     model::ParamLane& lane = *model::findParamLane(edited, ref.gameParam, ref.param);
                     model::ParamLanePoint& point =
                         *std::ranges::find(lane.points, param<std::string>(params, "point"),
                                            [](const model::ParamLanePoint& each) { return each.id.value; });
                     point.at = at ? checkedGameValue(game, "at", *at) : point.at;
                     point.value = value ? checkedValue(*target, *value) : point.value;
                     point.curve = curve.value_or(point.curve);
                     model::sortPoints(lane);
                 });
                 return laneResult(controller, ref.track, ref.gameParam, ref.param);
             },
         .display = ResultDisplay::dialog});
    registry.addAction({.id = "paramLane.removePoint",
                        .title = "Remove param lane point",
                        .description = "Removes a point from its param lane.",
                        .category = kLaneCategory,
                        .schema = {{"required", {"point"}}, {"properties", {{"point", {{"type", "string"}}}}}},
                        .run =
                            [&controller](const Json& params) {
                                const auto id = param<std::string>(params, "point");
                                const PointRef ref = findPoint(controller.project().document(), id);
                                editTrack(controller, ref.track, "remove param lane point", [&](model::Track& edited) {
                                    std::erase_if(
                                        model::findParamLane(edited, ref.gameParam, ref.param)->points,
                                        [&](const model::ParamLanePoint& point) { return point.id.value == id; });
                                });
                                return laneResult(controller, ref.track, ref.gameParam, ref.param);
                            },
                        .display = ResultDisplay::dialog});
}

}  // namespace

double checkedGameValue(const model::GameParam& game, const std::string& what, double value) {
    if (value < game.min || value > game.max) {
        throw AppError(std::format("{} must be from {} to {} for {}", what, game.min, game.max, game.name));
    }
    return value;
}

void registerGameParamActions(Registry& registry, ProjectController& controller, Nav& nav) {
    registerGameParams(registry, controller);
    registerParamLanes(registry, controller, nav);
}

}  // namespace emerick::app
