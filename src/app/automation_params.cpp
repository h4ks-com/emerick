#include "emerick/app/automation_params.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "emerick/app/instruments.hpp"

namespace emerick::app {

namespace {

// Stepped params with more than two steps stay out, as choices do.
void addPluginParams(std::vector<AutomationParam>& params, const model::Insert& insert, const engine::Plugin& plugin) {
    for (const engine::PluginParam& described : plugin.params()) {
        const bool toggle = described.stepped && described.max - described.min == 1.0;
        if (described.stepped && !toggle) {
            continue;
        }
        params.push_back({.id = insert.id.value + "." + described.name,
                          .title = plugin.name() + " " + described.name,
                          .minimum = described.min,
                          .maximum = described.max,
                          .value = plugin.paramValue(described.id).value_or(described.defaultValue),
                          .toggle = toggle,
                          .target = engine::AutomationTarget::insert,
                          .bus = {},
                          .unit = {},
                          .insert = insert.id.value,
                          .insertParam = described.id,
                          .plugin = true});
    }
}

std::vector<AutomationParam> audibleParams(const Registry& registry, const model::Document& document,
                                           const model::Track& track) {
    const TrackType* type = registry.trackType(track.kind);
    return type != nullptr && playsAudio(*type, track) ? trackParams(document, track) : std::vector<AutomationParam>{};
}

std::optional<AutomationParam> paramIn(std::vector<AutomationParam> params, std::string_view id) {
    const auto found = std::ranges::find(params, id, &AutomationParam::id);
    return found == params.end() ? std::nullopt : std::optional{std::move(*found)};
}

engine::AutomationPoint enginePoint(const model::AutomationPoint& point, float value) {
    return {.tick = point.tick, .value = value, .curve = point.curve};
}

engine::GamePoint gamePoint(const model::ParamLanePoint& point, float value) {
    return {.at = point.at, .value = value, .curve = point.curve};
}

// What a lane moves in the engine, and how a value of the lane reaches it.
struct LaneTarget {
    engine::AutomationTarget target = engine::AutomationTarget::gain;
    std::string bus;
    std::string insert;
    std::size_t param = 0;
    std::function<float(double)> processValue;
};

std::optional<LaneTarget> builtInTarget(const std::vector<AutomationParam>& params, const std::string& id) {
    const auto found = std::ranges::find(params, id, &AutomationParam::id);
    if (found == params.end()) {
        return std::nullopt;
    }
    return LaneTarget{.target = found->target,
                      .bus = found->bus,
                      .insert = found->insert,
                      .param = found->insertParam,
                      .processValue = [](double value) { return static_cast<float>(value); }};
}

// The plugin param a lane names as "<insert id>.<param name>", with the plugin that plays it.
std::optional<LaneTarget> pluginTarget(const model::Track& track, const PluginLookup& plugins,
                                       const std::string& laneParam) {
    const auto dot = laneParam.find('.');
    const auto insert = std::ranges::find(track.inserts, model::InsertId{laneParam.substr(0, dot)}, &model::Insert::id);
    auto plugin =
        dot != std::string::npos && insert != track.inserts.end() && insert->plugin ? plugins(insert->id) : nullptr;
    auto param = plugin ? paramNamed(plugin->params(), std::string_view{laneParam}.substr(dot + 1)) : std::nullopt;
    if (!param) {
        return std::nullopt;
    }
    return LaneTarget{
        .target = engine::AutomationTarget::insert,
        .bus = {},
        .insert = insert->id.value,
        .param = param->id,
        .processValue = [plugin = std::move(plugin), param = *param](double value) {
            return static_cast<float>(plugin->processValue(param.id, std::clamp(value, param.min, param.max)));
        }};
}

// The lanes of the track whose parameter resolves to a target and that hold points. Off plays none.
template <class Resolve>
EngineLanes lanesOf(const model::Track& track, const Resolve& resolve) {
    EngineLanes lanes;
    if (track.automationMode == model::AutomationMode::off) {
        return lanes;
    }
    for (const model::AutomationLane& lane : track.automation) {
        if (const auto target = resolve(lane.param); target && !lane.points.empty()) {
            lanes.time.push_back({.target = target->target,
                                  .bus = target->bus,
                                  .points = lane.points |
                                            std::views::transform([&](const model::AutomationPoint& point) {
                                                return enginePoint(point, target->processValue(point.value));
                                            }) |
                                            std::ranges::to<std::vector>(),
                                  .insert = target->insert,
                                  .param = target->param});
        }
    }
    for (const model::ParamLane& lane : track.paramLanes) {
        if (const auto target = resolve(lane.param); target && !lane.points.empty()) {
            lanes.game.push_back({.target = target->target,
                                  .bus = target->bus,
                                  .insert = target->insert,
                                  .param = target->param,
                                  .gameParam = lane.gameParam.value,
                                  .points = lane.points |
                                            std::views::transform([&](const model::ParamLanePoint& point) {
                                                return gamePoint(point, target->processValue(point.value));
                                            }) |
                                            std::ranges::to<std::vector>()});
        }
    }
    return lanes;
}

}  // namespace

std::vector<AutomationParam> automationParams(const Registry& registry, const model::Document& document,
                                              const model::Track& track, const PluginLookup& plugins) {
    std::vector<AutomationParam> params = audibleParams(registry, document, track);
    if (params.empty()) {
        return params;
    }
    for (const model::Insert& insert : track.inserts) {
        if (const auto plugin = insert.plugin ? plugins(insert.id) : nullptr) {
            addPluginParams(params, insert, *plugin);
        }
    }
    return params;
}

std::optional<AutomationParam> automationParam(const Registry& registry, const model::Document& document,
                                               const model::Track& track, const PluginLookup& plugins,
                                               std::string_view id) {
    return paramIn(automationParams(registry, document, track, plugins), id);
}

EngineLanes pluginLanes(const model::Track& track, const PluginLookup& plugins) {
    return lanesOf(track, [&](const std::string& id) { return pluginTarget(track, plugins, id); });
}

EngineLanes engineLanes(const Registry& registry, const model::Document& document, const model::Track& track) {
    const std::vector<AutomationParam> params = audibleParams(registry, document, track);
    return lanesOf(track, [&](const std::string& id) { return builtInTarget(params, id); });
}

}  // namespace emerick::app
