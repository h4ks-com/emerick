#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/app/params.hpp"
#include "emerick/app/position_range.hpp"
#include "emerick/engine/effects.hpp"
#include "emerick/model/project.hpp"

namespace emerick::app {

// The item whose id is idOrName, else the first one with that exact name.
template <typename Item>
const Item& findByIdOrName(const std::vector<Item>& items, const std::string& idOrName, std::string_view kind) {
    if (const auto byId = std::ranges::find(items, idOrName, [](const Item& item) { return item.id.value; });
        byId != items.end()) {
        return *byId;
    }
    if (const auto byName = std::ranges::find(items, idOrName, &Item::name); byName != items.end()) {
        return *byName;
    }
    throw AppError(std::format("no {} with id or name {}, read the project state for {} ids", kind, idOrName, kind));
}

// The marker with that id or name, which must have a length to be a part.
const model::Marker& findPartByIdOrName(const model::Document& document, const std::string& idOrName);
model::TrackId findTrackByIdOrName(const model::Project& project, const std::string& idOrName);
// Accepts a track id or an exact track name.
model::TrackId trackParam(const model::Project& project, const Json& params, const std::string& key = "track");
model::ClipId clipParam(const model::Project& project, const Json& params, const std::string& key = "clip");
// Accepts ticks or a "bar.beat.tick" string.
std::optional<core::Ticks> optionalPosition(const Json& params, const std::string& key, const core::TempoMap& tempo);
core::Ticks positionParam(const Json& params, const std::string& key, const core::TempoMap& tempo);
// The from and to params as positions, from the start and up to end by default, with to held at end. Throws AppError
// unless from comes before to.
PositionRange positionRange(const Json& params, const core::TempoMap& tempo, core::Ticks end);
// The schema properties positionRange reads.
Json positionRangeSchema();
// A length from start to the end param as a position, else the length param in ticks.
std::optional<core::Ticks> optionalLength(const Json& params, core::Ticks start, const core::TempoMap& tempo);

// The index of the choice the text names: the exact match, else the only case-insensitive match. Throws AppError naming
// up to three close choices when there is neither, and hint, such as where to read the choices.
std::size_t choiceIndex(std::string_view name, std::span<const std::string_view> choices, std::string_view text,
                        std::string_view hint);

const engine::EffectSpec& effectType(const std::string& type);
const engine::EffectParam& effectParamNamed(const engine::EffectSpec& spec, const std::string& name);
// Toggles store 0 or 1 and choices a whole index; a choice also accepts its name, such as "1/8".
double effectParamValue(const engine::EffectParam& described, const Json& value);

// The curve param, which must name linear, hold or smooth, or nothing when params has none.
std::optional<core::AutomationCurve> curveParam(const Json& params);

inline double rounded(double value, double step) { return std::round(value / step) * step; }
inline constexpr double kConfidenceStep = 0.001;
// A level in dB to a tenth, or null for silence.
inline Json levelDb(double value) { return std::isfinite(value) ? Json(rounded(value, 0.1)) : Json(nullptr); }

}  // namespace emerick::app
