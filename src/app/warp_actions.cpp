#include <QObject>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/event_wait.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/app/onset_cache.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/warp_plan.hpp"
#include "emerick/app/warp_renders.hpp"
#include "emerick/core/join.hpp"
#include "emerick/engine/pitch.hpp"
#include "emerick/model/clip_edit.hpp"
#include "emerick/model/clip_warp.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

constexpr double kDefaultOutlierMs = 30.0;
constexpr double kDefaultAlignWindowMs = 50.0;
constexpr double kReferenceA4Hz = 440.0;
constexpr std::chrono::minutes kRenderWait{5};

struct ClipAt {
    model::TrackId track;
    model::AudioClip clip;
};

ClipAt audioClipAt(const ProjectController& controller, const model::ClipId& id) {
    const auto found = controller.project().findClip(id);
    if (!found) {
        throw AppError("no clip " + id.value + ", read the project state for clip ids");
    }
    const auto* audio = std::get_if<model::AudioClip>(found->clip);
    if (audio == nullptr) {
        throw AppError("clip " + id.value + " is a MIDI clip, pass an audio clip");
    }
    return {.track = found->track->id, .clip = *audio};
}

std::vector<ClipAt> targetAudioClips(const ProjectController& controller, const Nav& nav, const Json& params) {
    return targetClips(controller, nav, params) | std::views::filter([&](const model::ClipId& id) {
               const auto found = controller.project().findClip(id);
               return params.contains("clip") || std::holds_alternative<model::AudioClip>(*found->clip);
           }) |
           std::views::transform([&](const model::ClipId& id) { return audioClipAt(controller, id); }) |
           std::ranges::to<std::vector>();
}

void editAudioClip(ProjectController& controller, const ClipAt& at, const std::string& name,
                   const std::function<void(model::AudioClip&)>& edit) {
    controller.project().editTrack(at.track, name, [&](model::Track& track) {
        auto clip = std::ranges::find(track.clips, at.clip.id,
                                      [](const model::Clip& candidate) { return model::clipId(candidate); });
        edit(std::get<model::AudioClip>(*clip));
    });
}

model::StretchMode modeParam(const Json& params) {
    const auto id = param<std::string>(params, "mode");
    const auto mode = model::stretchModeFromId(id);
    if (!mode) {
        throw AppError("mode must be auto, poly, mono, slice or speed, got " + id);
    }
    return *mode;
}

std::optional<model::TrackId> modeTrack(const ProjectController& controller, const Nav& nav, const Json& params) {
    if (!params.contains("track") || params.contains("clip")) {
        return std::nullopt;
    }
    return targetTrack(controller, nav, params);
}

Json setStretchMode(ProjectController& controller, const Nav& nav, const Json& params) {
    const model::StretchMode mode = modeParam(params);
    if (const auto track = modeTrack(controller, nav, params)) {
        controller.project().editTrack(*track, "set stretch mode", [mode](model::Track& edited) {
            edited.stretchMode = mode;
            for (model::Clip& clip : edited.clips) {
                if (auto* audio = std::get_if<model::AudioClip>(&clip)) {
                    audio->stretchMode = mode;
                }
            }
        });
        return trackResult(controller, *track);
    }
    const std::vector<ClipAt> clips = targetAudioClips(controller, nav, params);
    controller.project().group("set stretch mode", [&] {
        for (const ClipAt& at : clips) {
            editAudioClip(controller, at, "set stretch mode",
                          [mode](model::AudioClip& clip) { clip.stretchMode = mode; });
        }
    });
    return clipResults(controller, clips | std::views::transform([](const ClipAt& at) { return at.clip.id; }) |
                                       std::ranges::to<std::vector>());
}

Grid gridParam(const Registry& registry, const Json& params) {
    const Grid grid{
        .step = optionalParam<core::Ticks>(params, "grid").value_or(gridTicks(registry)),
        .swing = optionalParam<double>(params, "swing").value_or(registry.settingValue(kSwingSetting).get<double>())};
    if (grid.step <= 0) {
        throw AppError("grid must be a positive number of ticks, such as 240 for sixteenths");
    }
    return grid;
}

double sensitivityParam(const Json& params) {
    return std::clamp(optionalParam<double>(params, "sensitivity").value_or(kDefaultOnsetSensitivity), 0.0, 1.0);
}

std::shared_ptr<const AudioOnsets> analysisOf(ProjectController& controller, const model::AudioClip& clip,
                                              double sensitivity) {
    return controller.onsets().analyze(audioClipPath(clip, controller.folder()), sensitivity);
}

std::vector<ClipOnset> onsetsOf(ProjectController& controller, const model::AudioClip& clip, double sensitivity) {
    return clipOnsets(clip, *analysisOf(controller, clip, sensitivity), controller.project().document().tempo,
                      controller.sampleRate());
}

Json onsetsResult(ProjectController& controller, const Registry& registry, const Json& params) {
    const ClipAt at = audioClipAt(controller, clipParam(controller.project(), params));
    const core::TempoMap& tempo = controller.project().document().tempo;
    const Grid grid = gridParam(registry, params);
    const double outlierMs = optionalParam<double>(params, "outlierMs").value_or(kDefaultOutlierMs);
    const double sensitivity = sensitivityParam(params);
    const std::vector<ClipOnset> onsets = onsetsOf(controller, at.clip, sensitivity);
    Json rows = Json::array();
    Json outliers = Json::array();
    double sum = 0.0;
    double sumAbs = 0.0;
    double maxAbs = 0.0;
    for (const ClipOnset& onset : onsets) {
        const double offset = gridOffsetMs(onset.timelineSec, grid, tempo);
        Json row{{"id", onset.id},
                 {"srcSec", onset.srcSec},
                 {"tick", onset.tick},
                 {"bbt", tempo.toBarBeatTick(onset.tick).format()},
                 {"offsetMs", rounded(offset, 0.1)},
                 {"strength", rounded(onset.strength, 0.01)},
                 {"confidence", rounded(onset.confidence, 0.01)}};
        if (onset.pitchHz) {
            row["pitchHz"] = rounded(*onset.pitchHz, 0.1);
            row["note"] = engine::noteName(engine::nearestNote(*onset.pitchHz, kReferenceA4Hz).midiNote);
        }
        rows.push_back(std::move(row));
        sum += offset;
        sumAbs += std::abs(offset);
        maxAbs = std::max(maxAbs, std::abs(offset));
        if (std::abs(offset) > outlierMs) {
            outliers.push_back(onset.id);
        }
    }
    const double count = std::max<double>(1.0, static_cast<double>(onsets.size()));
    return {{"clip", at.clip.id.value},
            {"grid", grid.step},
            {"onsets", rows},
            {"summary",
             {{"count", onsets.size()},
              {"meanAbsMs", rounded(sumAbs / count, 0.1)},
              {"maxAbsMs", rounded(maxAbs, 0.1)},
              {"leanMs", rounded(sum / count, 0.1)},
              {"outlierMs", outlierMs},
              {"outliers", outliers}}},
            {"recommendedMode", engine::stretchModeId(analysisOf(controller, at.clip, sensitivity)->recommended)}};
}

Json planResult(const ProjectController& controller, const ClipAt& at, const WarpPlan& plan, bool applied) {
    const core::TempoMap& tempo = controller.project().document().tempo;
    return {{"clip", at.clip.id.value},
            {"applied", applied},
            {"moves", plan.moves | std::views::transform([&](const MarkerMove& move) {
                          return Json{{"id", move.id},
                                      {"srcSec", move.srcSec},
                                      {"fromTick", move.from},
                                      {"toTick", move.to},
                                      {"shiftMs", rounded(tempo.msBetween(move.from, move.to), 0.1)}};
                      }) | std::ranges::to<Json::array_t>()},
            {"ratios", plan.ratios | std::views::transform([](const SegmentRatio& segment) {
                           return Json{
                               {"from", segment.from}, {"to", segment.to}, {"ratio", rounded(segment.ratio, 0.001)}};
                       }) | std::ranges::to<Json::array_t>()},
            {"warnings", plan.warnings},
            {"warpMarkers", clipResult(controller, at.clip.id).value("warpMarkers", Json::array())}};
}

Json applyPlan(ProjectController& controller, const ClipAt& at, const WarpPlan& plan, bool dryRun,
               const std::string& name) {
    if (!dryRun) {
        editAudioClip(controller, at, name, [&](model::AudioClip& clip) { clip.warp = plan.markers; });
    }
    return planResult(controller, at, plan, !dryRun);
}

Json quantizeAudio(ProjectController& controller, const Registry& registry, const Nav& nav, const Json& params) {
    const QuantizeOptions options{.grid = gridParam(registry, params),
                                  .strength = optionalParam<double>(params, "strength").value_or(0.7),
                                  .windowMs = optionalParam<double>(params, "windowMs")};
    const bool dryRun = optionalParam<bool>(params, "dryRun").value_or(false);
    const std::vector<ClipAt> clips = targetAudioClips(controller, nav, params);
    Json results = Json::array();
    controller.project().group("quantize audio", [&] {
        for (const ClipAt& at : clips) {
            const WarpPlan plan = planQuantize(at.clip, onsetsOf(controller, at.clip, sensitivityParam(params)),
                                               controller.project().document().tempo, options);
            results.push_back(applyPlan(controller, at, plan, dryRun, "quantize audio"));
        }
    });
    return params.contains("clip") ? results.front() : Json{{"clips", results}};
}

Json alignAudio(ProjectController& controller, const Nav& nav, const Json& params) {
    const ClipAt reference = audioClipAt(controller, clipParam(controller.project(), params, "reference"));
    const double sensitivity = sensitivityParam(params);
    const std::vector<ClipOnset> wanted = onsetsOf(controller, reference.clip, sensitivity);
    const bool dryRun = optionalParam<bool>(params, "dryRun").value_or(false);
    Json results = Json::array();
    controller.project().group("align audio", [&] {
        for (const ClipAt& at : targetAudioClips(controller, nav, params)) {
            if (at.clip.id == reference.clip.id) {
                continue;
            }
            const WarpPlan plan = planAlign(at.clip, onsetsOf(controller, at.clip, sensitivity), wanted,
                                            controller.project().document().tempo,
                                            optionalParam<double>(params, "windowMs").value_or(kDefaultAlignWindowMs));
            results.push_back(applyPlan(controller, at, plan, dryRun, "align audio"));
        }
    });
    if (results.empty()) {
        throw AppError("pass a clip to align other than the reference");
    }
    return params.contains("clip") ? results.front() : Json{{"clips", results}};
}

std::vector<MenuChoice> referenceChoices(const ProjectController& controller, const Nav& nav) {
    const std::vector<model::ClipId> selected = selectedClips(controller, nav);
    const auto found = selected.empty() ? std::nullopt : controller.project().findClip(selected.front());
    if (!found) {
        return {};
    }
    const core::Ticks start = model::clipStart(*found->clip);
    const core::Ticks end = model::clipEnd(*found->clip);
    std::vector<MenuChoice> choices;
    for (const model::Track& track : controller.project().document().tracks) {
        for (const model::Clip& clip : track.clips) {
            const auto* audio = std::get_if<model::AudioClip>(&clip);
            if (&track != found->track && audio != nullptr && audio->start < end &&
                audio->start + audio->length > start) {
                choices.push_back({.id = audio->id.value,
                                   .title = track.name + (audio->name.empty() ? "" : " / " + audio->name),
                                   .params = {{"reference", audio->id.value}}});
            }
        }
    }
    return choices;
}

Json setWarpMarkers(ProjectController& controller, const Json& params) {
    const ClipAt at = audioClipAt(controller, clipParam(controller.project(), params));
    std::vector<model::WarpMarker> markers =
        param<Json>(params, "markers") | std::views::transform([&](const Json& marker) {
            return model::WarpMarker{.srcSec = param<double>(marker, "srcSec"),
                                     .tick = param<core::Ticks>(marker, "tick") - at.clip.start};
        }) |
        std::ranges::to<std::vector>();
    std::ranges::sort(markers, {}, &model::WarpMarker::srcSec);
    model::AudioClip warped = at.clip;
    warped.warp = markers;
    const auto points = model::warpPoints(warped, controller.project().document().tempo, controller.sampleRate());
    if (const auto error = core::warpError(points)) {
        throw AppError(*error + ", so later srcSec values need later ticks");
    }
    editAudioClip(controller, at, "set warp markers", [&](model::AudioClip& clip) { clip.warp = markers; });
    return clipResult(controller, at.clip.id);
}

void syncRenders(ProjectController& controller) {
    controller.warpRenders().sync(controller.project().document(), controller.folder(), controller.sampleRate(),
                                  controller.onsets());
}

void reconvertWarpedTracks(ProjectController& controller) {
    for (const model::Track& track : controller.project().document().tracks) {
        if (std::ranges::any_of(track.clips, [](const model::Clip& clip) {
                const auto* audio = std::get_if<model::AudioClip>(&clip);
                return audio != nullptr && !audio->warp.empty();
            })) {
            controller.reconvert(track.id);
        }
    }
}

// Throws AppError naming each warped clip in scope that has no render once its render finished or failed.
void waitForRenders(ProjectController& controller, const ClipScope& scope) {
    WarpRenders& renders = controller.warpRenders();
    syncRenders(controller);
    if (!processEventsUntil([&] { return !renders.rendering(scope); }, kRenderWait)) {
        throw AppError("warped audio clips still render, try again in a moment");
    }
    const std::vector<engine::SessionError> errors = renders.errors(scope);
    if (!errors.empty()) {
        throw AppError(core::join(errors | std::views::transform(&engine::SessionError::message), "; "));
    }
}

engine::Channels sourceSpan(const AudioData& audio, core::Frames offset, core::Frames frames) {
    return audio.channels | std::views::transform([&](const std::vector<float>& channel) {
               std::vector<float> span(static_cast<std::size_t>(frames), 0.0F);
               for (core::Frames i = 0; i < frames; ++i) {
                   const core::Frames at = offset + i;
                   if (at >= 0 && std::cmp_less(at, channel.size())) {
                       span[static_cast<std::size_t>(i)] = channel[static_cast<std::size_t>(at)];
                   }
               }
               return span;
           }) |
           std::ranges::to<std::vector>();
}

Json compareAudio(ProjectController& controller, const Registry& registry, const Json& params) {
    const ClipAt at = audioClipAt(controller, clipParam(controller.project(), params));
    if (at.clip.warp.empty()) {
        throw AppError("clip " + at.clip.id.value + " has no warp markers to compare, quantize or warp it first");
    }
    const core::TempoMap& tempo = controller.project().document().tempo;
    const double rate = controller.sampleRate();
    waitForRenders(controller, [&](const model::TrackId&, const model::ClipId& clip) { return clip == at.clip.id; });
    const auto rendered = controller.warpRenders().renderedFile(at.clip, controller.folder());
    if (!rendered) {
        throw AppError("clip " + at.clip.id.value + " has no warp render yet, try again in a moment");
    }
    const AudioData after = readAudio(*rendered);
    const AudioData source = readAudio(audioClipPath(at.clip, controller.folder()));
    const engine::Channels before = sourceSpan(source, at.clip.sourceOffset, model::clipFrames(at.clip, tempo, rate));
    const WarpComparison result = compareWarp(before, after.channels, rate, tempo.ticksToSeconds(at.clip.start),
                                              gridParam(registry, params), tempo);
    return {{"clip", at.clip.id.value},
            {"onsetsBefore", result.onsetsBefore},
            {"onsetsAfter", result.onsetsAfter},
            {"timingErrorBeforeMs", rounded(result.timingBeforeMs, 0.1)},
            {"timingErrorAfterMs", rounded(result.timingAfterMs, 0.1)},
            {"pitchDriftCents", result.pitchDriftCents ? Json(rounded(*result.pitchDriftCents, 0.1)) : Json(nullptr)},
            {"sharpnessChangeDb", rounded(result.sharpnessChangeDb, 0.1)},
            {"levelChangeDb", rounded(result.levelChangeDb, 0.1)}};
}

Json modeSchema() {
    return {{"type", "string"},
            {"enum", model::kStretchModes | std::views::transform([](const model::StretchModeName& name) {
                         return std::string{name.id};
                     }) | std::ranges::to<std::vector>()}};
}

Json gridSchema() {
    return {{"grid", {{"type", "integer"}, {"minimum", 1}}},
            {"swing", {{"type", "number"}, {"minimum", 0}, {"maximum", model::kMaxSwing}}}};
}

}  // namespace

void registerWarpActions(Registry& registry, ProjectController& controller, Nav& nav) {
    registry.addRenderWait([&controller](const model::Document&, const std::vector<model::TrackId>& tracks) {
        waitForRenders(controller, [&](const model::TrackId& track, const model::ClipId&) {
            return std::ranges::contains(tracks, track);
        });
    });
    const auto reconvert = [&controller] { reconvertWarpedTracks(controller); };
    QObject::connect(&controller.onsets(), &OnsetCache::analyzed, &controller, reconvert);
    QObject::connect(&controller.warpRenders(), &WarpRenders::rendered, &controller, reconvert);
    QObject::connect(&controller.warpRenders(), &WarpRenders::hashed, &controller, reconvert);
    const auto onAudioClips = [&controller, &nav](const Json& params) {
        return targetClipsAre(controller, nav, params, ClipType::audio);
    };
    const Json clipSchema{{"type", "string"}};
    Json onsetProperties = gridSchema();
    onsetProperties.update({{"clip", clipSchema},
                            {"sensitivity", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
                            {"outlierMs", {{"type", "number"}, {"minimum", 0}}}});
    registry.addAction(
        {.id = "audio.onsets",
         .title = "List audio onsets",
         .description = "Lists the note starts of an audio clip, each with a stable id, its second in the file, its "
                        "tick on the timeline, its offset from the grid in ms (early when negative), its strength and "
                        "confidence from 0 to 1 and its pitch when it holds one, with a summary of the timing and the "
                        "stretch mode that suits the clip. Grid is in ticks and defaults to the piano roll grid; "
                        "sensitivity from 0 to 1 finds softer notes as it rises.",
         .aliases = {"transients", "detect onsets", "note starts", "timing analysis"},
         .category = "Audio",
         .schema = {{"required", {"clip"}}, {"properties", onsetProperties}},
         .run = [&controller, &registry](const Json& params) { return onsetsResult(controller, registry, params); }});
    Json quantizeProperties = gridSchema();
    quantizeProperties.update({{"clip", clipSchema},
                               {"strength", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
                               {"windowMs", {{"type", "number"}, {"minimum", 0}}},
                               {"sensitivity", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
                               {"dryRun", {{"type", "boolean"}}}});
    registry.addAction(
        {.id = "audio.quantize",
         .title = "Quantize audio",
         .description = "Puts a warp marker on every onset of the audio clip, or of the selected audio clips, and "
                        "moves each toward the grid by strength (0.7 by default), stretching the audio between them "
                        "with the pitch kept. Onsets further than windowMs from the grid stay put. Returns the moves, "
                        "the stretch of every segment and warnings for stretches outside 0.75 to 1.33, which likely "
                        "smear; dryRun returns the plan without applying it.",
         .aliases = {"quantise audio", "flex quantize", "tighten timing", "fix audio timing"},
         .category = "Audio",
         .appliesTo = onAudioClips,
         .schema = {{"properties", quantizeProperties}},
         .run = [&controller, &registry,
                 &nav](const Json& params) { return quantizeAudio(controller, registry, nav, params); },
         .menus = {kClipContextMenu}});
    registry.addAction(
        {.id = "audio.alignTo",
         .title = "Align audio to clip",
         .description = "Warps the audio clip, or the selected audio clips, so each onset lands on the nearest onset "
                        "of the reference clip within windowMs (50 by default), as for a double-tracked take.",
         .aliases = {"align takes", "match timing", "double track"},
         .category = "Audio",
         .appliesTo = onAudioClips,
         .schema = {{"required", {"reference"}},
                    {"properties",
                     {{"clip", clipSchema},
                      {"reference", clipSchema},
                      {"windowMs", {{"type", "number"}, {"minimum", 0}}},
                      {"sensitivity", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
                      {"dryRun", {{"type", "boolean"}}}}}},
         .run = [&controller, &nav](const Json& params) { return alignAudio(controller, nav, params); },
         .menus = {kClipContextMenu},
         .submenu = [&controller, &nav] { return referenceChoices(controller, nav); }});
    registry.addAction(
        {.id = "clip.setWarpMarkers",
         .title = "Set warp markers",
         .description = "Replaces the audio clip's warp markers: each plays the file at srcSec when the timeline "
                        "reaches tick, and the audio stretches between them with the clip's stretch mode.",
         .aliases = {"warp", "flex markers", "time stretch"},
         .category = "Audio",
         .schema = {{"required", {"clip", "markers"}},
                    {"properties",
                     {{"clip", clipSchema},
                      {"markers",
                       {{"type", "array"},
                        {"items",
                         {{"type", "object"},
                          {"required", {"srcSec", "tick"}},
                          {"properties", {{"srcSec", {{"type", "number"}}}, {"tick", {{"type", "integer"}}}}}}}}}}}},
         .run = [&controller](const Json& params) { return setWarpMarkers(controller, params); }});
    registry.addAction({.id = "clip.clearWarp",
                        .title = "Remove warp markers",
                        .description = "Removes the warp markers of the audio clip or the selected audio clips, so "
                                       "they play their files unstretched.",
                        .aliases = {"unwarp", "reset warp", "clear flex"},
                        .category = "Audio",
                        .appliesTo = onAudioClips,
                        .schema = {{"properties", {{"clip", clipSchema}}}},
                        .run =
                            [&controller, &nav](const Json& params) {
                                const std::vector<ClipAt> clips = targetAudioClips(controller, nav, params);
                                controller.project().group("remove warp markers", [&] {
                                    for (const ClipAt& at : clips) {
                                        editAudioClip(controller, at, "remove warp markers",
                                                      [](model::AudioClip& clip) { clip.warp.clear(); });
                                    }
                                });
                                return clipResults(controller, clips | std::views::transform([](const ClipAt& at) {
                                                                   return at.clip.id;
                                                               }) | std::ranges::to<std::vector>());
                            },
                        .menus = {kClipContextMenu}});
    registry.addAction(
        {.id = "clip.setStretchMode",
         .title = "Set stretch mode",
         .description = "Sets how warped audio clips stretch: poly for chords and mixes, mono for one voice, slice to "
                        "move hits without stretching, speed to resample with the pitch following, or auto to pick "
                        "from the audio. It sets the clip or the selected audio clips, or with track the track's "
                        "default, which new clips on it start with, and every audio clip on it.",
         .aliases = {"flex mode", "warp mode", "time stretch algorithm"},
         .category = "Audio",
         .appliesTo = onAudioClips,
         .schema = {{"required", {"mode"}},
                    {"properties", {{"clip", clipSchema}, {"track", {{"type", "string"}}}, {"mode", modeSchema()}}}},
         .run = [&controller, &nav](const Json& params) { return setStretchMode(controller, nav, params); },
         .menus = {kClipContextMenu},
         .submenu =
             [] {
                 return model::kStretchModes | std::views::transform([](const model::StretchModeName& name) {
                            return MenuChoice{.id = std::string{name.id},
                                              .title = std::string{name.title},
                                              .params = {{"mode", std::string{name.id}}}};
                        }) |
                        std::ranges::to<std::vector>();
             },
         .current =
             [&controller, &nav](const Json& params) {
                 if (const auto track = modeTrack(controller, nav, params)) {
                     return std::string{model::stretchModeId(controller.project().track(*track)->stretchMode)};
                 }
                 const auto clips = targetAudioClips(controller, nav, params);
                 return clips.empty() ? std::string{}
                                      : std::string{model::stretchModeId(clips.front().clip.stretchMode)};
             }});
    registry.addAction(
        {.id = "track.toggleWarpView",
         .title = "Toggle warp view",
         .description = "Shows or hides the warp view of the audio track, or the selected track: the onsets and warp "
                        "markers of its clips, which a click and a drag edit.",
         .aliases = {"flex view", "show warp markers", "show onsets", "show transients"},
         .category = "Audio",
         .schema = {{"properties", {{"track", {{"type", "string"}}}}}},
         .run = [&controller, &nav](const Json& params) {
             const QString id = QString::fromStdString(targetTrack(controller, nav, params).value);
             QStringList shown = nav.warpTracks();
             if (!shown.removeOne(id)) {
                 shown.append(id);
             }
             nav.setWarpTracks(shown);
             return Json{{"track", id.toStdString()}, {"warpView", shown.contains(id)}};
         }});
    Json compareProperties = gridSchema();
    compareProperties["clip"] = clipSchema;
    registry.addAction(
        {.id = "audio.compare",
         .title = "Compare warped audio",
         .description = "Measures a warped clip's render against the clip as it played unwarped: the mean distance "
                        "of the onsets from the grid in ms before and after, the median pitch drift in cents, the "
                        "change of the attacks' sharpness in dB and of the level in dB. It waits for the render.",
         .aliases = {"check warp", "warp quality", "verify quantize"},
         .category = "Audio",
         .schema = {{"required", {"clip"}}, {"properties", compareProperties}},
         .run = [&controller, &registry](const Json& params) { return compareAudio(controller, registry, params); }});
}

}  // namespace emerick::app
