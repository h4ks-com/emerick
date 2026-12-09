#include "emerick/app/action_params.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "emerick/core/fuzzy.hpp"
#include "emerick/core/join.hpp"

namespace emerick::app {

namespace {

std::string closeChoices(std::span<const std::string_view> choices, std::string_view query) {
    constexpr std::size_t kSuggestions = 3;
    std::vector<std::pair<double, std::string_view>> scored;
    for (const std::string_view choice : choices) {
        if (const auto match = core::fuzzyMatch(query, choice)) {
            scored.emplace_back(match->score, choice);
        }
    }
    const auto count = std::min(kSuggestions, scored.size());
    std::ranges::partial_sort(scored, scored.begin() + static_cast<std::ptrdiff_t>(count), std::greater{},
                              &std::pair<double, std::string_view>::first);
    return core::join(scored | std::views::take(count) |
                          std::views::transform([](const auto& entry) { return std::format("\"{}\"", entry.second); }),
                      ", ");
}

}  // namespace

model::TrackId trackParam(const model::Project& project, const Json& params, const std::string& key) {
    return findTrackByIdOrName(project, param<std::string>(params, key));
}

const model::Marker& findPartByIdOrName(const model::Document& document, const std::string& idOrName) {
    const model::Marker& found = findByIdOrName(document.markers, idOrName, "part");
    if (found.length == 0) {
        throw AppError(found.name + " has no length, make it a part with marker.setLength");
    }
    return found;
}

model::TrackId findTrackByIdOrName(const model::Project& project, const std::string& idOrName) {
    return findByIdOrName(project.document().tracks, idOrName, "track").id;
}

model::ClipId clipParam(const model::Project& project, const Json& params, const std::string& key) {
    model::ClipId id{param<std::string>(params, key)};
    if (!project.findClip(id)) {
        throw AppError("no clip " + id.value + ", read the project state for clip ids");
    }
    return id;
}

std::optional<core::Ticks> optionalPosition(const Json& params, const std::string& key, const core::TempoMap& tempo) {
    const auto found = params.find(key);
    if (found == params.end() || found->is_null()) {
        return std::nullopt;
    }
    if (found->is_number_integer()) {
        return found->get<core::Ticks>();
    }
    if (found->is_string()) {
        try {
            return tempo.fromBarBeatTick(core::BarBeatTick::parse(found->get<std::string>()));
        } catch (const std::invalid_argument& error) {
            throw AppError("param " + key + ": " + error.what());
        }
    }
    throw AppError("param " + key + " expects ticks or a bar.beat.tick string, got " + found->dump());
}

core::Ticks positionParam(const Json& params, const std::string& key, const core::TempoMap& tempo) {
    if (const auto ticks = optionalPosition(params, key, tempo)) {
        return *ticks;
    }
    throw AppError("missing param " + key);
}

PositionRange positionRange(const Json& params, const core::TempoMap& tempo, core::Ticks end) {
    const PositionRange range{.from = optionalPosition(params, "from", tempo).value_or(0),
                              .to = std::min(optionalPosition(params, "to", tempo).value_or(end), end)};
    if (range.from < 0 || range.from >= range.to) {
        throw AppError(std::format("give from before to, both from {} to the project end {}",
                                   tempo.toBarBeatTick(0).format(), tempo.toBarBeatTick(end).format()));
    }
    return range;
}

Json positionRangeSchema() { return {{"from", Json::object()}, {"to", Json::object()}}; }

std::optional<core::Ticks> optionalLength(const Json& params, core::Ticks start, const core::TempoMap& tempo) {
    if (const auto end = optionalPosition(params, "end", tempo)) {
        return *end - start;
    }
    return optionalParam<core::Ticks>(params, "length");
}

const engine::EffectSpec& effectType(const std::string& type) {
    const engine::EffectSpec* spec = engine::findEffect(type);
    if (spec == nullptr) {
        const std::string known = core::join(engine::kEffects | std::views::transform(&engine::EffectSpec::id), ", ");
        throw AppError("unknown effect type " + type + ", use one of " + known);
    }
    return *spec;
}

const engine::EffectParam& effectParamNamed(const engine::EffectSpec& spec, const std::string& name) {
    const auto index = engine::paramIndex(spec, name);
    if (!index) {
        const std::string known = core::join(spec.params | std::views::transform(&engine::EffectParam::id), ", ");
        throw AppError(std::string{spec.title} + " has no param " + name + ", use one of " + known);
    }
    return spec.params[*index];
}

std::size_t choiceIndex(std::string_view name, std::span<const std::string_view> choices, std::string_view text,
                        std::string_view hint) {
    if (const auto exact = std::ranges::find(choices, text); exact != choices.end()) {
        return static_cast<std::size_t>(exact - choices.begin());
    }
    const std::string wanted = core::toLower(text);
    const auto same = [&](std::string_view choice) { return core::toLower(choice) == wanted; };
    const auto first = std::ranges::find_if(choices, same);
    if (first != choices.end() && std::ranges::count_if(choices, same) == 1) {
        return static_cast<std::size_t>(first - choices.begin());
    }
    const std::string close = closeChoices(choices, wanted);
    throw AppError(std::format("{} has no choice \"{}\", {}{}", name, text,
                               close.empty() ? "" : "did you mean " + close + " or ", hint));
}

double effectParamValue(const engine::EffectParam& described, const Json& value) {
    double number = 0.0;
    if (value.is_string() && described.kind == engine::ParamKind::choice) {
        const std::string known = core::join(described.choices, ", ");
        number = static_cast<double>(choiceIndex("param " + std::string{described.id}, described.choices,
                                                 value.get<std::string>(), "use one of " + known));
    } else if (value.is_number()) {
        number = value.get<double>();
    } else {
        throw AppError("param " + std::string{described.id} + " takes a number, got " + value.dump());
    }
    switch (described.kind) {
        case engine::ParamKind::toggle:
            number = number != 0.0 ? 1.0 : 0.0;
            break;
        case engine::ParamKind::choice:
            number = std::round(number);
            break;
        case engine::ParamKind::number:
            break;
    }
    return std::clamp(number, static_cast<double>(described.minimum), static_cast<double>(described.maximum));
}

std::optional<core::AutomationCurve> curveParam(const Json& params) {
    const auto id = optionalParam<std::string>(params, "curve");
    if (!id) {
        return std::nullopt;
    }
    const auto curve = core::automationCurveFromId(*id);
    if (!curve) {
        throw AppError("curve must be linear, hold or smooth, not " + *id);
    }
    return curve;
}

}  // namespace emerick::app
