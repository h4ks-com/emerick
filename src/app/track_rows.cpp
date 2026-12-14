#include "emerick/app/track_rows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <ranges>
#include <string>
#include <utility>
#include <variant>

#include "emerick/app/project_view.hpp"
#include "emerick/app/variant.hpp"
#include "emerick/core/automation.hpp"
#include "emerick/core/fade.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/core/plugin_format.hpp"
#include "emerick/model/automation.hpp"
#include "emerick/model/clip_edit.hpp"
#include "emerick/model/controls.hpp"
#include "emerick/model/midi_notes.hpp"
#include "gm_sounds.hpp"

namespace emerick::app {

namespace {

constexpr std::array kLaneScaleNames{"linear", "logarithmic", "fader"};

QVariant pointEntry(const model::AutomationPoint& point) {
    return QVariantMap{{"id", qs(point.id.value)},
                       {"tick", QVariant::fromValue(point.tick)},
                       {"value", point.value},
                       {"curve", qs(std::string{core::automationCurveId(point.curve)})}};
}

}  // namespace

QVariantList noteList(const model::MidiClip& clip, core::Ticks from) {
    return clip.notes | std::views::transform([from](const model::Note& note) {
               return QVariant{QVariantMap{{"id", qs(note.id.value)},
                                           {"pitch", note.pitch},
                                           {"velocity", note.velocity},
                                           {"start", QVariant::fromValue(from + note.start)},
                                           {"length", QVariant::fromValue(note.length)},
                                           {"channel", note.channel},
                                           {"lyric", qs(note.lyric)}}};
           }) |
           std::ranges::to<QVariantList>();
}

// The second of the file a warped clip plays at a second of the timeline: linear between its markers, and at the file's
// speed outside them, as its render plays.
double warpedSourceSeconds(const model::AudioClip& clip, const core::TempoMap& tempo, double seconds) {
    const auto timeline = [&](const model::WarpMarker& marker) {
        return tempo.ticksToSeconds(clip.start + marker.tick);
    };
    const auto after = std::ranges::find_if(clip.warp, [&](const auto& marker) { return timeline(marker) > seconds; });
    if (after == clip.warp.begin() || after == clip.warp.end()) {
        const model::WarpMarker& nearest = after == clip.warp.begin() ? clip.warp.front() : clip.warp.back();
        return nearest.srcSec + seconds - timeline(nearest);
    }
    const model::WarpMarker& before = *std::prev(after);
    const double share = (seconds - timeline(before)) / (timeline(*after) - timeline(before));
    return before.srcSec + share * (after->srcSec - before.srcSec);
}

// The stretch of a warped clip between each pair of neighbors among its start, its markers and its end, with the span
// of the file each stretch plays, in frames at the sample rate, so the view draws the waveform as it will play.
QVariantList warpSegments(const model::AudioClip& clip, const RowContext& context) {
    const core::TempoMap& tempo = context.tempo;
    const core::Ticks end = clip.start + clip.length;
    std::vector<core::Ticks> edges{clip.start};
    for (const model::WarpMarker& marker : clip.warp) {
        if (const core::Ticks at = clip.start + marker.tick; at > edges.back() && at < end) {
            edges.push_back(at);
        }
    }
    edges.push_back(end);
    QVariantList segments;
    for (std::size_t index = 1; index < edges.size(); ++index) {
        const double first = tempo.ticksToSeconds(edges[index - 1]);
        const double last = tempo.ticksToSeconds(edges[index]);
        const double from = warpedSourceSeconds(clip, tempo, first);
        const double played = warpedSourceSeconds(clip, tempo, last) - from;
        segments.append(QVariantMap{{"start", QVariant::fromValue(edges[index - 1])},
                                    {"end", QVariant::fromValue(edges[index])},
                                    {"offset", QVariant::fromValue(std::llround(from * context.sampleRate))},
                                    {"frames", QVariant::fromValue(std::llround(played * context.sampleRate))},
                                    {"ratio", played > 0 ? (last - first) / played : 1.0}});
    }
    return segments;
}

QVariantList warpMarkerList(const model::AudioClip& clip) {
    return clip.warp | std::views::transform([&](const model::WarpMarker& marker) {
               return QVariant{
                   QVariantMap{{"srcSec", marker.srcSec}, {"tick", QVariant::fromValue(clip.start + marker.tick)}}};
           }) |
           std::ranges::to<QVariantList>();
}

QVariantMap clipEntry(const model::Clip& clip, int take, const RowContext& context) {
    const core::TempoMap& tempo = context.tempo;
    const core::Ticks start = model::clipStart(clip);
    const core::Ticks end = model::clipEnd(clip);
    QVariantMap entry{{"id", qs(model::clipId(clip).value)},
                      {"take", take},
                      {"muted", model::clipMuted(clip)},
                      {"name", qs(model::clipName(clip))},
                      {"start", QVariant::fromValue(start)},
                      {"length", QVariant::fromValue(model::clipLength(clip))},
                      {"end", QVariant::fromValue(end)},
                      {"startText", qs(tempo.toBarBeatTick(start).format())},
                      {"endText", qs(tempo.toBarBeatTick(end).format())},
                      {"lengthText", qs(tempo.durationText(end - start))}};
    std::visit(
        core::Overloaded{
            [&](const model::AudioClip& audio) {
                const std::filesystem::path file{audio.file};
                const core::Frames frames = tempo.framesBetween(start, end, context.sampleRate);
                entry.insert(QVariantMap{{"type", "audio"},
                                         {"fadeIn", QVariant::fromValue(audio.fadeIn)},
                                         {"fadeOut", QVariant::fromValue(audio.fadeOut)},
                                         {"fadeInShape", qs(std::string{core::fadeShapeId(audio.fadeInShape)})},
                                         {"fadeOutShape", qs(std::string{core::fadeShapeId(audio.fadeOutShape)})},
                                         {"fadeInCurve", audio.fadeInCurve},
                                         {"fadeOutCurve", audio.fadeOutCurve},
                                         {"gainDb", audio.gainDb},
                                         {"file", qs((file.is_absolute() ? file : context.folder / file).string())},
                                         {"sourceOffset", QVariant::fromValue(audio.sourceOffset)},
                                         {"frames", QVariant::fromValue(frames)},
                                         {"warp", warpMarkerList(audio)},
                                         {"stretchMode", qs(std::string{model::stretchModeId(audio.stretchMode)})}});
                if (!audio.warp.empty()) {
                    entry.insert("segments", warpSegments(audio, context));
                }
            },
            [&](const model::MidiClip& midi) {
                entry.insert(QVariantMap{{"type", "midi"}, {"notes", noteList(midi)}, {"looped", model::looped(midi)}});
            }},
        clip);
    return entry;
}

std::vector<TakeEntry> takeEntries(const model::Track& track, const model::TakeGroupId& group) {
    const model::Clip* active = model::activeTake(track, group);
    std::vector<TakeEntry> entries;
    for (const model::Clip* clip : model::takesOf(track, group)) {
        const std::string& name = model::clipName(*clip);
        const auto place = std::ranges::find_if(track.clips, [&](const model::Clip& each) { return &each == clip; });
        entries.push_back({.clip = clip,
                           .title = name.empty() ? "Take " + std::to_string(place - track.clips.begin() + 1) : name,
                           .active = clip == active});
    }
    return entries;
}

// A take of a group lists its group's takes, so the clip can show how many there are and pick another.
QVariantMap takeEntry(const model::Track& track, const model::Clip& clip) {
    const model::TakeGroupId& group = model::clipTakeGroup(clip);
    QVariantList list;
    for (const TakeEntry& entry : takeEntries(track, group)) {
        list.append(QVariantMap{
            {"id", qs(model::clipId(*entry.clip).value)}, {"title", qs(entry.title)}, {"active", entry.active}});
    }
    return {{"takeGroup", qs(group.value)}, {"takes", list}};
}

QVariantList clipList(const model::Track& track, const RowContext& context) {
    QVariantList clips;
    int take = 0;
    for (const model::Clip& clip : track.clips) {
        QVariantMap entry = clipEntry(clip, ++take, context);
        if (!model::clipTakeGroup(clip).empty()) {
            entry.insert(takeEntry(track, clip));
        }
        clips.append(entry);
    }
    return clips;
}

QVariantList laneList(const model::Track& track) {
    return track.automation | std::views::transform([](const model::AutomationLane& lane) {
               return QVariant{QVariantMap{
                   {"param", qs(lane.param)},
                   {"points", lane.points | std::views::transform(pointEntry) | std::ranges::to<QVariantList>()}}};
           }) |
           std::ranges::to<QVariantList>();
}

QVariantList paramLaneList(const model::Track& track, const model::Document& document) {
    const auto gameOf = [&](const model::ParamLane& lane) {
        return std::ranges::find(document.gameParams, lane.gameParam, &model::GameParam::id);
    };
    return track.paramLanes |
           std::views::filter([&](const model::ParamLane& lane) { return gameOf(lane) != document.gameParams.end(); }) |
           std::views::transform([&](const model::ParamLane& lane) {
               const model::GameParam& game = *gameOf(lane);
               return QVariant{
                   QVariantMap{{"gameParam", qs(game.id.value)},
                               {"gameName", qs(game.name)},
                               {"min", game.min},
                               {"max", game.max},
                               {"param", qs(lane.param)},
                               {"points", lane.points | std::views::transform([](const model::ParamLanePoint& point) {
                                              return QVariant{QVariantMap{
                                                  {"id", qs(point.id.value)},
                                                  {"tick", point.at},
                                                  {"value", point.value},
                                                  {"curve", qs(std::string{core::automationCurveId(point.curve)})}}};
                                          }) | std::ranges::to<QVariantList>()}}};
           }) |
           std::ranges::to<QVariantList>();
}

QVariantList paramLaneChoices(const model::Track& track, const model::Document& document,
                              std::span<const AutomationParam> params) {
    QVariantList choices;
    for (const model::GameParam& game : document.gameParams) {
        for (const AutomationParam& param : params) {
            if (model::findParamLane(track, game.id, param.id) == nullptr) {
                choices.append(
                    QVariantMap{{"id", qs(game.id.value + ":" + param.id)},
                                {"title", qs(param.title + " by " + game.name)},
                                {"params", QVariantMap{{"gameParam", qs(game.id.value)}, {"param", qs(param.id)}}}});
            }
        }
    }
    return choices;
}

QVariantMap audioRouteEntry(const model::AudioRoute& route) {
    QVariantList channels;
    std::ranges::copy(route.channels, std::back_inserter(channels));
    return {{"device", qs(route.deviceId)}, {"channels", channels}};
}

// The source names the route's entry in the MIDI input picker: its source track's id, or else its port's.
QVariantMap midiRouteEntry(const model::MidiRoute& route) {
    return {{"port", qs(route.portId)},
            {"sourceTrack", qs(route.sourceTrack.value)},
            {"source", qs(route.sourceTrack.empty() ? route.portId : route.sourceTrack.value)},
            {"channel", route.channel},
            {"thru", route.thru},
            {"sysex", route.sysex}};
}

QVariantList sendList(const model::Track& track, const model::Document& document,
                      const std::function<double(const model::Send&)>& level) {
    return track.sends | std::views::transform([&](const model::Send& send) {
               const model::Track* bus = model::findTrack(document, send.bus);
               return QVariant{QVariantMap{{"bus", qs(send.bus.value)},
                                           {"busName", bus != nullptr ? qs(bus->name) : QString{}},
                                           {"db", level(send)},
                                           {"pre", send.pre},
                                           {"enabled", send.enabled}}};
           }) |
           std::ranges::to<QVariantList>();
}

QVariantList insertList(const model::Track& track) {
    return toVariant(track.inserts | std::views::transform(insertState) | std::ranges::to<Json::array_t>()).toList();
}

QList<double> controlPointList(const model::MidiClip& clip, const QString& lane) {
    const auto control = model::parseControl(lane.toStdString());
    if (!control) {
        return {};
    }
    QList<double> flat;
    for (const model::ControlPoint& point : model::controlPoints(clip, *control)) {
        flat << static_cast<double>(point.at) << point.value;
    }
    return flat;
}

namespace {

std::string bundledSound(const model::PluginSlot& slot) {
    const Json state = Json::parse(slot.state.begin(), slot.state.end(), nullptr, false);
    if (!state.is_object()) {
        return {};
    }
    if (slot.pluginId == kGeneralMidiPluginId) {
        const auto sound = state.value("sound", -1);
        return sound >= 0 && std::cmp_less(sound, gm::kSounds.size())
                   ? std::string{gm::kSounds.at(static_cast<std::size_t>(sound))}
                   : std::string{};
    }
    if (slot.pluginId == kVoicesPluginId && state.contains("voice") && state.at("voice").is_object()) {
        const Json& voice = state.at("voice");
        return voice.value("pack", std::string{}) + " / " + voice.value("name", std::string{});
    }
    if (slot.pluginId == kSamplerPluginId) {
        return std::filesystem::path{state.value("path", std::string{})}.stem().string();
    }
    return {};
}

}  // namespace

QVariantMap instrumentEntry(const model::Track& track) {
    if (!track.instrument) {
        return {};
    }
    const model::PluginSlot& slot = *track.instrument;
    return {{"name", qs(slot.name)},
            {"format", qs(std::string{core::pluginFormatName(slot.format).title})},
            {"sound", qs(bundledSound(slot))}};
}

QVariantList paramList(std::span<const AutomationParam> params) {
    return params | std::views::transform([](const AutomationParam& param) {
               return QVariant{QVariantMap{{"id", qs(param.id)},
                                           {"title", qs(param.title)},
                                           {"minimum", param.minimum},
                                           {"maximum", param.maximum},
                                           {"value", param.value},
                                           {"toggle", param.toggle},
                                           {"unit", qs(param.unit)},
                                           {"scale", kLaneScaleNames.at(std::to_underlying(param.scale))}}};
           }) |
           std::ranges::to<QVariantList>();
}

}  // namespace emerick::app
