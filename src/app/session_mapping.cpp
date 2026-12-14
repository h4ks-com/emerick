#include "emerick/app/session_mapping.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/automation_params.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

engine::AudioRoute toEngine(const model::AudioRoute& route) { return {route.deviceId, route.channels}; }

engine::MidiRoute toEngine(const model::MidiRoute& route) { return {route.portId, route.channel}; }

engine::AudioClip toEngine(const model::AudioClip& clip, const std::filesystem::path& folder,
                           const RenderedClipFile& rendered) {
    const std::optional<std::filesystem::path> render = rendered ? rendered(clip) : std::nullopt;
    return {.path = render.value_or(audioClipPath(clip, folder)),
            .start = clip.start,
            .length = clip.length,
            .sourceOffset = render ? 0 : clip.sourceOffset,
            .gain = gainFromDb(clip.gainDb),
            .fadeIn = clip.fadeIn,
            .fadeOut = clip.fadeOut,
            .fadeInCurve = core::fadeCurve(clip.fadeInShape, clip.fadeInCurve),
            .fadeOutCurve = core::fadeCurve(clip.fadeOutShape, clip.fadeOutCurve)};
}

engine::MidiClip toEngine(const model::MidiClip& clip) {
    const auto toEvent = [](const model::MidiEvent& event) { return engine::MidiEvent{event.at, event.bytes}; };
    return {.start = clip.start,
            .events = model::clipEvents(clip) | std::views::transform(toEvent) | std::ranges::to<std::vector>()};
}

engine::Track commonFields(const model::Track& track, engine::TrackKind kind) {
    return {.id = track.id.value,
            .kind = kind,
            .armed = track.armed,
            .mute = track.mute,
            .solo = track.solo,
            .monitor = track.monitor,
            .gain = gainFromDb(track.gainDb),
            .trim = gainFromDb(track.trimDb),
            .pan = static_cast<float>(track.pan),
            .audioIn = {},
            .audioOut = {},
            .midiIn = {},
            .midiInTrack = {},
            .midiOut = {},
            .midiThru = false,
            .claimsSysex = false,
            .recordDelayMs = track.recordDelayMs,
            .outputBus = {},
            .captureOut = {},
            .chainOut = {},
            .sends = {},
            .inserts = {},
            .audioClips = {},
            .midiClips = {},
            .automation = {},
            .gameLanes = {},
            .instrument = {}};
}

// An insert of a type this build does not know stays silent, and a param it does not know is ignored.
std::optional<engine::Insert> toEngine(const model::Insert& insert) {
    const engine::EffectSpec* spec = engine::findEffect(insert.type);
    if (spec == nullptr) {
        return std::nullopt;
    }
    engine::EffectParams params = engine::defaultParams(*spec);
    for (const auto& [id, value] : insert.params) {
        if (const auto index = engine::paramIndex(*spec, id)) {
            const engine::EffectParam& described = spec->params[*index];
            params.at(*index) = std::clamp(static_cast<float>(value), described.minimum, described.maximum);
        }
    }
    return engine::Insert{
        .id = insert.id.value, .type = spec->type, .bypass = insert.bypass, .params = params, .plugin = nullptr};
}

std::vector<engine::Insert> toEngineInserts(const std::vector<model::Insert>& inserts) {
    std::vector<engine::Insert> mapped;
    for (const model::Insert& insert : inserts) {
        if (auto effect = toEngine(insert)) {
            mapped.push_back(std::move(*effect));
        }
    }
    return mapped;
}

// Disabled sends stay in the model so they keep their level, and play nothing.
void addBusRoutes(engine::Track& result, const model::Track& track) {
    result.audioOut = toEngine(track.audioOut);
    result.outputBus = track.outputBus.value;
    result.sends = track.sends | std::views::filter(&model::Send::enabled) |
                   std::views::transform([](const model::Send& send) {
                       return engine::Send{.bus = send.bus.value, .gain = gainFromDb(send.levelDb), .pre = send.pre};
                   }) |
                   std::ranges::to<std::vector>();
    result.inserts = toEngineInserts(track.inserts);
}

}  // namespace

float gainFromDb(double db) { return static_cast<float>(std::pow(10.0, db / 20.0)); }

engine::PanLaw panLawFromSettings(const Registry& registry) {
    if (registry.setting(kPanLawSetting) == nullptr) {
        return engine::PanLaw::compensated;
    }
    const Json value = registry.settingValue(kPanLawSetting);
    const auto* const found =
        std::ranges::find(kPanLaws, value, [](const NamedPanLaw& entry) { return Json(entry.name); });
    return found == kPanLaws.end() ? engine::PanLaw::compensated : found->law;
}

engine::Track audioEngineTrack(const model::Track& track, const std::filesystem::path& folder,
                               const RenderedClipFile& rendered) {
    engine::Track result = commonFields(track, engine::TrackKind::audio);
    result.audioIn = toEngine(track.audioIn);
    addBusRoutes(result, track);
    for (const model::Clip& clip : track.clips | std::views::filter(std::not_fn(model::clipMuted))) {
        std::visit(core::Overloaded{[&](const model::AudioClip& audio) {
                                        result.audioClips.push_back(toEngine(audio, folder, rendered));
                                    },
                                    [](const model::MidiClip&) {}},
                   clip);
    }
    return result;
}

engine::Track busEngineTrack(const model::Track& track) {
    engine::Track result = commonFields(track, engine::TrackKind::bus);
    addBusRoutes(result, track);
    return result;
}

engine::Track midiEngineTrack(const model::Track& track) {
    engine::Track result = commonFields(track, engine::TrackKind::midi);
    result.midiIn = toEngine(track.midiIn);
    result.midiInTrack = track.midiIn.sourceTrack.value;
    result.midiOut = toEngine(track.midiOut);
    result.midiThru = track.midiOut.thru;
    result.claimsSysex = track.midiIn.sysex;
    for (const model::Clip& clip : track.clips | std::views::filter(std::not_fn(model::clipMuted))) {
        std::visit(core::Overloaded{[](const model::AudioClip&) {},
                                    [&](const model::MidiClip& midi) { result.midiClips.push_back(toEngine(midi)); }},
                   clip);
    }
    return result;
}

double defaultGameValue(const model::GameParam& param) { return param.defaultValue; }

engine::Session toSession(const model::Document& document, const Registry& registry,
                          const std::filesystem::path& folder, EngineTrackCache& cache, const GameValueOf& gameValue) {
    engine::Session session{
        .tempo = document.tempo,
        .tracks = {},
        .clockPorts = document.clockPorts,
        .takeFolder = folder / "audio",
        .metronome = {},
        .panLaw = panLawFromSettings(registry),
        .masterGain = gainFromDb(document.masterGainDb),
        .masterInserts = {},
        .parts = {},
        .gameParams = document.gameParams | std::views::transform([&](const model::GameParam& param) {
                          return engine::GameValue{.id = param.id.value, .value = static_cast<float>(gameValue(param))};
                      }) |
                      std::ranges::to<std::vector>(),
        .taps = {}};
    session.masterInserts = toEngineInserts(document.master.inserts);
    if (cache.tempo != document.tempo || cache.folder != folder) {
        cache = {.tempo = document.tempo, .folder = folder, .tracks = {}};
    }
    const PlaybackContext context{.tempo = document.tempo, .folder = folder, .document = &document};
    std::map<std::string, EngineTrackCache::Entry> kept;
    for (const model::Track& track : document.tracks) {
        const TrackType* type = registry.trackType(track.kind);
        if (type == nullptr || !type->toEngine) {
            continue;
        }
        auto entry = cache.tracks.extract(track.id.value);
        if (entry.empty() || type->readsOtherTracks || entry.mapped().source != track) {
            engine::Track converted = type->toEngine(track, context);
            if (type->routes.midi && track.instrument) {
                addBusRoutes(converted, track);
            }
            kept.insert_or_assign(track.id.value, EngineTrackCache::Entry{track, std::move(converted)});
        } else {
            kept.insert(std::move(entry));
        }
        session.tracks.push_back(kept.at(track.id.value).converted);
        EngineLanes lanes = engineLanes(registry, document, track);
        session.tracks.back().automation = std::move(lanes.time);
        session.tracks.back().gameLanes = std::move(lanes.game);
    }
    session.sendStart = std::ranges::none_of(document.tracks, [&](const model::Track& track) {
        const TrackType* type = registry.trackType(track.kind);
        return type != nullptr && type->holdsStart && type->holdsStart(document);
    });
    cache.tracks = std::move(kept);
    return session;
}

void attachPluginInserts(engine::Track& track, const model::Track& source, const PluginLookup& plugins) {
    if (std::ranges::none_of(source.inserts, [](const model::Insert& insert) { return insert.plugin.has_value(); })) {
        return;
    }
    std::vector<engine::Insert> chain;
    for (const model::Insert& insert : source.inserts) {
        if (!insert.plugin) {
            const auto builtIn = std::ranges::find(track.inserts, insert.id.value, &engine::Insert::id);
            if (builtIn != track.inserts.end()) {
                chain.push_back(*builtIn);
            }
        } else if (auto plugin = plugins(insert.id)) {
            chain.push_back(
                {.id = insert.id.value, .bypass = insert.bypass, .params = {}, .plugin = std::move(plugin)});
        }
    }
    track.inserts = std::move(chain);
    EngineLanes lanes = pluginLanes(source, plugins);
    std::ranges::move(lanes.time, std::back_inserter(track.automation));
    std::ranges::move(lanes.game, std::back_inserter(track.gameLanes));
}

engine::Session toSession(const model::Document& document, const Registry& registry,
                          const std::filesystem::path& folder) {
    EngineTrackCache cache;
    return toSession(document, registry, folder, cache);
}

namespace {

engine::TimeRange timeRange(const model::Marker& marker) {
    return {.start = marker.at, .end = marker.at + marker.length};
}

std::optional<engine::TimeRange> optionalTimeRange(const model::Marker* marker) {
    return marker == nullptr ? std::nullopt : std::optional{timeRange(*marker)};
}

}  // namespace

engine::PartChange partChange(const model::Marker& part, core::PartSync sync, const model::Marker* via) {
    return {.part = timeRange(part),
            .loops = part.role == model::PartRole::loop,
            .via = optionalTimeRange(via),
            .sync = sync};
}

engine::PartChange partChange(const model::Document& document, const model::PartMove& move) {
    const model::PartTrigger& trigger = *move.trigger;
    return partChange(*move.to, trigger.when, trigger.via ? model::findMarker(document, *trigger.via) : nullptr);
}

void addParts(engine::Session& session, const model::Document& document) {
    const auto followAction = [&](const model::PartFollow& follow) {
        const model::Marker& to = *model::findMarker(document, follow.to);
        return engine::FollowAction{
            .to = timeRange(to),
            .loops = to.role == model::PartRole::loop,
            .via = follow.via ? optionalTimeRange(model::findMarker(document, *follow.via)) : std::nullopt,
            .chance = follow.chance};
    };
    const auto sessionPart = [&](const model::Marker* part) {
        return engine::SessionPart{
            .range = timeRange(*part),
            .follows = part->follows | std::views::transform(followAction) | std::ranges::to<std::vector>()};
    };
    session.parts = model::parts(document) | std::views::transform(sessionPart) | std::ranges::to<std::vector>();
}

std::vector<engine::SessionError> dropUnusableDevices(engine::Session& session,
                                                      std::span<const engine::AudioDeviceInfo> devices,
                                                      std::span<const engine::MidiPortInfo> ports, double sampleRate) {
    std::vector<engine::SessionError> errors;
    const auto plugged = [&](const std::string& portId, bool input) {
        return std::ranges::any_of(
            ports, [&](const engine::MidiPortInfo& port) { return port.id == portId && port.isInput == input; });
    };
    const auto dropPort = [&](const std::string& owner, engine::MidiRoute& route, bool input) {
        if (route.portId.empty() || plugged(route.portId, input)) {
            return;
        }
        errors.push_back({owner, engine::missingMidiPort(route.portId, input)});
        route.portId.clear();
    };
    std::erase_if(session.clockPorts, [&](const std::string& port) { return !plugged(port, false); });
    dropPort(engine::kMetronomeId, session.metronome.midiOut, false);
    const auto drop = [&](const std::string& owner, engine::AudioRoute& route, const std::string& missingText) {
        if (route.deviceId.empty()) {
            return;
        }
        const auto device = std::ranges::find(devices, route.deviceId, &engine::AudioDeviceInfo::id);
        auto problem =
            device == devices.end() ? std::optional{missingText} : engine::unsupportedRate(*device, sampleRate);
        if (problem) {
            errors.push_back({owner, std::move(*problem)});
            route = {};
        }
    };
    for (engine::Track& track : session.tracks) {
        for (auto [route, side] : {std::pair{&track.audioIn, "input"}, std::pair{&track.audioOut, "output"}}) {
            drop(track.id, *route,
                 std::string{"the audio "} + side + " device " + route->deviceId +
                     " is missing, pick a device in the inspector");
        }
        for (engine::AudioRoute* route : {&track.captureOut, &track.chainOut}) {
            drop(track.id, *route, "the audio output device " + route->deviceId + " is missing");
        }
        dropPort(track.id, track.midiIn, true);
        dropPort(track.id, track.midiOut, false);
    }
    engine::AudioRoute& metronome = session.metronome.audioOut;
    drop(engine::kMetronomeId, metronome,
         "the metronome output device " + metronome.deviceId + " is missing, so it plays on the main output");
    return errors;
}

std::vector<engine::SessionError> dropInputsWithoutMicrophone(engine::Session& session, MicrophoneAccess access) {
    std::vector<engine::SessionError> errors;
    const auto problem = microphoneProblem(access);
    if (!problem) {
        return errors;
    }
    for (engine::Track& track : session.tracks) {
        if (!track.audioIn.deviceId.empty() && (track.armed || track.monitor)) {
            errors.push_back({track.id, *problem});
            track.audioIn = {};
        }
    }
    return errors;
}

void repairDeviceIds(model::Document& document, std::span<const engine::AudioDeviceInfo> devices) {
    const auto repair = [&](model::AudioRoute& route) {
        if (route.deviceId.empty() || std::ranges::contains(devices, route.deviceId, &engine::AudioDeviceInfo::id)) {
            return;
        }
        const auto known = std::ranges::find_if(
            devices, [&](const engine::AudioDeviceInfo& device) { return route.deviceId.starts_with(device.id); });
        if (known != devices.end()) {
            route.deviceId = known->id;
        }
    };
    for (model::Track& track : document.tracks) {
        repair(track.audioIn);
        repair(track.audioOut);
    }
}

}  // namespace emerick::app
