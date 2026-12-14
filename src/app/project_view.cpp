#include "emerick/app/project_view.hpp"

#include <QPointF>
#include <algorithm>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "emerick/core/fade.hpp"
#include "emerick/core/midi.hpp"
#include "emerick/core/part_sync.hpp"
#include "emerick/core/plugin_format.hpp"
#include "emerick/engine/effects.hpp"
#include "emerick/model/controls.hpp"
#include "emerick/model/json.hpp"
#include "emerick/model/midi_notes.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

namespace {

core::FadeShape shapeOf(const QString& shape) {
    return core::fadeShapeFromId(shape.toStdString()).value_or(core::FadeShape::linear);
}

}  // namespace

QString positionText(const core::TempoMap& tempo, core::Ticks ticks) {
    const core::BarBeatTick position = tempo.toBarBeatTick(ticks);
    return QStringLiteral("%1 . %2 . %3").arg(position.bar).arg(position.beat).arg(position.tick, 3, 10, QChar('0'));
}

QString tempoText(const core::TempoMap& tempo) {
    return QStringLiteral("%1   %2/%3").arg(tempo.bpm).arg(tempo.meter.numerator).arg(tempo.meter.denominator);
}

QString ticksText(const core::TempoMap& tempo, core::Ticks ticks, bool duration) {
    return qs(duration ? tempo.durationText(ticks) : tempo.toBarBeatTick(ticks).format());
}

QVariantMap cycleEntry(const model::Cycle& cycle) {
    return {{"enabled", cycle.enabled},
            {"start", QVariant::fromValue<qint64>(cycle.start)},
            {"end", QVariant::fromValue<qint64>(cycle.end)}};
}

QVariantList fadeCurvePoints(const QString& shape, double curve) {
    constexpr int kSteps = 32;
    const core::FadeCurve fade = core::fadeCurve(shapeOf(shape), curve);
    return std::views::iota(0, kSteps + 1) | std::views::transform([&](int step) {
               const float t = static_cast<float>(step) / kSteps;
               return QVariant{QPointF{t, core::fadeCurveGain(fade, t)}};
           }) |
           std::ranges::to<QVariantList>();
}

double fadeCurveThroughMidpoint(const QString& shape, double gain) {
    return core::curveThroughMidpoint(shapeOf(shape), gain);
}

namespace {

Json markerFields(const model::Marker& marker, int number, const core::TempoMap& tempo) {
    return {{"id", marker.id.value},
            {"name", marker.name},
            {"number", number},
            {"at", marker.at},
            {"position", tempo.toBarBeatTick(marker.at).format()},
            {"color", marker.color ? Json(*marker.color) : Json(nullptr)},
            {"length", marker.length},
            {"lengthText", tempo.durationText(marker.length)},
            {"role", model::partRoleId(marker.role)},
            {"roleTitle", model::partRoleTitle(marker.role)}};
}

}  // namespace

Json markerState(const model::Marker& marker, int number, const core::TempoMap& tempo) {
    Json state = markerFields(marker, number, tempo);
    state["triggers"] = model::toJson(marker.triggers);
    state["follows"] = model::toJson(marker.follows);
    return state;
}

const model::Marker* partAt(const model::Document& document, core::Ticks at) {
    const auto holds = [&](const model::Marker& marker) {
        return marker.length > 0 && marker.at <= at && at < marker.at + marker.length;
    };
    const auto found = std::ranges::find_if(document.markers | std::views::reverse, holds);
    return found == std::ranges::rend(document.markers) ? nullptr : &*found;
}

namespace {

std::string partName(const model::Document& document, const model::MarkerId& id) {
    const model::Marker* part = model::findMarker(document, id);
    return part == nullptr ? id.value : part->name;
}

std::string viaSuffix(const model::Document& document, const std::optional<model::MarkerId>& via) {
    return via ? ", via " + partName(document, *via) : "";
}

Json triggerView(const model::Document& document, const model::PartTrigger& trigger) {
    std::string summary = trigger.event;
    if (trigger.from) {
        summary += " from " + partName(document, *trigger.from);
    }
    summary += ", " + std::string{model::partSyncTitle(trigger.when)} + viaSuffix(document, trigger.via);
    return {{"event", trigger.event},
            {"from", trigger.from ? Json(trigger.from->value) : Json(nullptr)},
            {"summary", summary}};
}

Json followView(const model::Document& document, const model::PartFollow& follow) {
    const std::string summary = std::format("follow {}, chance {}", partName(document, follow.to), follow.chance) +
                                viaSuffix(document, follow.via);
    return {{"to", follow.to.value}, {"chance", follow.chance}, {"summary", summary}};
}

std::string countdownText(core::Ticks ticks, core::Ticks ticksPerBeat) {
    const core::Ticks beats = (ticks + ticksPerBeat - 1) / ticksPerBeat;
    return beats <= 0 ? "now" : std::format("in {} {}", beats, beats == 1 ? "beat" : "beats");
}

Json choice(std::string_view id, std::string_view name) { return {{"id", id}, {"name", name}}; }

// A choice per pad, leaving out the pad with the id except.
Json::array_t partChoices(const Json::array_t& pads, std::string_view except) {
    return pads | std::views::filter([&](const Json& pad) { return pad.at("id").get<std::string>() != except; }) |
           std::views::transform([](const Json& pad) {
               return choice(pad.at("id").get<std::string>(), pad.at("name").get<std::string>());
           }) |
           std::ranges::to<Json::array_t>();
}

Json padState(const model::Document& document, const model::Marker& marker, int number, const PartsNow& now,
              core::Ticks position, bool transportPlaying) {
    const bool playing = transportPlaying && now.playing == &marker;
    const bool queued = now.queued && now.queued->part == marker.id;
    Json pad = markerFields(marker, number, document.tempo);
    pad["triggers"] =
        marker.triggers |
        std::views::transform([&](const model::PartTrigger& trigger) { return triggerView(document, trigger); }) |
        std::ranges::to<Json::array_t>();
    pad["follows"] =
        marker.follows |
        std::views::transform([&](const model::PartFollow& follow) { return followView(document, follow); }) |
        std::ranges::to<Json::array_t>();
    pad["state"] = playing ? "playing" : "idle";
    if (queued) {
        pad["state"] = "queued";
    }
    pad["progress"] =
        playing ? std::clamp(static_cast<double>(position - marker.at) / static_cast<double>(marker.length), 0.0, 1.0)
                : 0.0;
    return pad;
}

}  // namespace

Json partsView(const model::Document& document, const PartsNow& now, core::Ticks position, core::Ticks ticksPerBeat,
               bool transportPlaying) {
    Json::array_t pads;
    Json::array_t fills{choice("", "No fill")};
    std::vector<std::string> events;
    int number = 0;
    for (const model::Marker& marker : document.markers) {
        ++number;
        if (marker.length == 0) {
            continue;
        }
        Json pad = padState(document, marker, number, now, position, transportPlaying);
        const bool queued = now.queued && now.queued->part == marker.id;
        pad["queuedIn"] = queued ? countdownText(now.queued->at - position, ticksPerBeat) : "";
        pads.push_back(std::move(pad));
        if (marker.role == model::PartRole::fill) {
            fills.push_back(choice(marker.id.value, marker.name));
        }
        for (const model::PartTrigger& trigger : marker.triggers) {
            if (std::ranges::find(events, trigger.event) == events.end()) {
                events.push_back(trigger.event);
            }
        }
    }
    const Json::array_t tos = partChoices(pads, "");
    for (Json& pad : pads) {
        Json::array_t froms{choice("", "Any part")};
        std::ranges::move(partChoices(pads, pad.at("id").get<std::string>()), std::back_inserter(froms));
        pad["froms"] = std::move(froms);
        pad["tos"] = tos;
    }
    return {{"pads", std::move(pads)},
            {"fills", std::move(fills)},
            {"events", std::move(events)},
            {"whens", core::kPartSyncs | std::views::transform([](const core::PartSyncName& when) {
                          return choice(when.id, when.title);
                      }) | std::ranges::to<Json::array_t>()},
            {"when", model::partSyncId(model::PartTrigger{}.when)}};
}

std::string eventMessage(const std::string& event, const model::Marker* playing, bool wasPlaying,
                         const model::EventMove& eventMove) {
    const auto& move = eventMove.move;
    if (!move) {
        return "No trigger for " + event + (wasPlaying && playing != nullptr ? " from " + playing->name : "");
    }
    if (eventMove.stays) {
        return "Already playing " + move->to->name;
    }
    return wasPlaying ? "Playing " + move->to->name + " next" : "Playing " + move->to->name;
}

double gameParamValue(const model::GameParam& param, const std::map<std::string, double>& live) {
    const auto found = live.find(param.id.value);
    return found == live.end() ? param.defaultValue : std::clamp(found->second, param.min, param.max);
}

QVariantList gameParamsList(const model::Document& document, const std::map<std::string, double>& live) {
    return document.gameParams | std::views::transform([&live](const model::GameParam& param) {
               return QVariant{QVariantMap{{"id", QString::fromStdString(param.id.value)},
                                           {"name", QString::fromStdString(param.name)},
                                           {"min", param.min},
                                           {"max", param.max},
                                           {"default", param.defaultValue},
                                           {"value", gameParamValue(param, live)}}};
           }) |
           std::ranges::to<QVariantList>();
}

Json markersState(const model::Document& document) {
    return std::views::zip(std::views::iota(1), document.markers) | std::views::transform([&](const auto& entry) {
               return markerState(std::get<1>(entry), std::get<0>(entry), document.tempo);
           }) |
           std::ranges::to<Json::array_t>();
}

Json insertState(const model::Insert& insert) {
    const engine::EffectSpec* spec = engine::findEffect(insert.type);
    Json state{{"id", insert.id.value},
               {"type", insert.type},
               {"title", spec != nullptr ? std::string{spec->title} : insert.type},
               {"bypass", insert.bypass},
               {"params", insert.params}};
    if (insert.plugin) {
        const std::string& vendor = insert.plugin->vendor;
        state["title"] = vendor.empty() || insert.plugin->name.starts_with(vendor) ? insert.plugin->name
                                                                                   : vendor + " " + insert.plugin->name;
        state["plugin"] = {{"id", insert.plugin->pluginId},
                           {"format", core::pluginFormatName(insert.plugin->format).id},
                           {"name", insert.plugin->name},
                           {"bundle", insert.plugin->bundle}};
    }
    return state;
}

Json insertsState(const std::vector<model::Insert>& inserts) {
    return inserts | std::views::transform(insertState) | std::ranges::to<Json::array_t>();
}

namespace {

constexpr model::Control kSustain{.kind = model::ControlKind::controller, .number = core::midi::kSustainCc};

}  // namespace

Json laneChoices(const model::MidiClip& clip) {
    const std::vector<model::Control> present = model::controlsIn(clip);
    const auto choice = [&](std::string_view id, const std::string& title) {
        const auto control = model::parseControl(id);
        if (!control) {
            return Json{{"id", id},
                        {"title", title},
                        {"hasData", !clip.notes.empty()},
                        {"minimum", 1},
                        {"maximum", model::kMaxVelocity},
                        {"switched", false}};
        }
        return Json{{"id", id},
                    {"title", title},
                    {"hasData", std::ranges::contains(present, *control)},
                    {"minimum", model::controlMinimum(*control)},
                    {"maximum", model::controlMaximum(*control)},
                    {"switched", *control == kSustain}};
    };
    Json choices = Json::array();
    for (const LaneName& name : kStandardLanes) {
        choices.push_back(choice(name.id, std::string{name.title}));
    }
    for (const model::Control control : present) {
        const std::string id = model::controlId(control);
        if (!std::ranges::contains(kStandardLanes, std::string_view{id}, &LaneName::id)) {
            choices.push_back(choice(id, "CC " + std::to_string(control.number)));
        }
    }
    return choices;
}

}  // namespace emerick::app
