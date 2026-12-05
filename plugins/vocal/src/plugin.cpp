#include "emerick/vocal/plugin.hpp"

#include <QStandardPaths>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "editor_actions.hpp"
#include "emerick/app/action_params.hpp"
#include "emerick/app/event_wait.hpp"
#include "emerick/app/libraries.hpp"
#include "emerick/app/params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/variant.hpp"
#include "emerick/vocal/pitch_line.hpp"
#include "render_cache.hpp"

namespace emerick::vocal {

namespace {

using app::AppError;
using app::Json;

constexpr const char* kVocalIcon = "music-note";
constexpr int kNewClipBars = 4;
constexpr std::chrono::seconds kRenderWait{600};
// The editor draws the sung pitch line from a point every 20 ms.
constexpr std::size_t kPitchStride = 4;

bool isVocal(const model::Track& track) { return track.kind == kVocalKind; }

std::vector<model::TrackId> vocalTracks(const model::Document& document) {
    return document.tracks | std::views::filter(isVocal) | std::views::transform(&model::Track::id) |
           std::ranges::to<std::vector>();
}

}  // namespace

model::TrackId vocalTrack(const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    const model::Project& project = controller.project();
    if (params.contains("track")) {
        const model::TrackId id = app::trackParam(project, params);
        if (!isVocal(*project.track(id))) {
            throw AppError("track " + project.track(id)->name + " is no vocal track, add one with vocal.add");
        }
        return id;
    }
    const model::Track* selected = project.track(model::TrackId{nav.selectedTrack().toStdString()});
    if (selected != nullptr && isVocal(*selected)) {
        return selected->id;
    }
    const std::vector<model::TrackId> vocals = vocalTracks(project.document());
    if (vocals.empty()) {
        throw AppError("add a vocal track with vocal.add first");
    }
    if (vocals.size() > 1) {
        throw AppError("pass track, the project has " + std::to_string(vocals.size()) + " vocal tracks");
    }
    return vocals.front();
}

namespace {

std::vector<model::TrackId> chosenTracks(const app::ProjectController& controller, const app::Nav& nav,
                                         const Json& params) {
    return params.contains("track") ? std::vector{vocalTrack(controller, nav, params)}
                                    : vocalTracks(controller.project().document());
}

Json trackStatusJson(Renders& renders, const model::Track& track) {
    const TrackStatus status = renders.status(track);
    const auto count = [&](PhraseState state) {
        return std::ranges::count(status.phrases, state, &PhraseStatus::state);
    };
    Json phrases = Json::array();
    for (const PhraseStatus& phrase : status.phrases) {
        Json entry{{"start", phrase.phrase.startTick},
                   {"end", phrase.phrase.endTick},
                   {"state", kPhraseStateNames.at(static_cast<std::size_t>(phrase.state))}};
        if (!phrase.error.empty()) {
            entry["error"] = phrase.error;
        }
        phrases.push_back(std::move(entry));
    }
    const VocalSettings settings = settingsOf(track);
    Json result{{"track", track.id.value},
                {"name", track.name},
                {"voice", settings.voice},
                {"language", settings.language},
                {"ready", count(PhraseState::ready)},
                {"failed", count(PhraseState::failed)},
                {"total", status.phrases.size()},
                {"rendering", status.voiceError.empty() &&
                                  count(PhraseState::ready) + count(PhraseState::failed) < std::ssize(status.phrases)},
                {"phrases", phrases}};
    if (!status.voiceError.empty()) {
        result["voiceError"] = status.voiceError;
    }
    return result;
}

Json statusResult(Renders& renders, const app::ProjectController& controller, const std::vector<model::TrackId>& ids) {
    Json tracks = Json::array();
    std::size_t ready = 0;
    std::size_t total = 0;
    for (const model::TrackId& id : ids) {
        Json track = trackStatusJson(renders, *controller.project().track(id));
        ready += track.at("ready").get<std::size_t>();
        total += track.at("total").get<std::size_t>();
        tracks.push_back(std::move(track));
    }
    return {{"tracks", tracks}, {"message", std::format("{} of {} phrases ready", ready, total)}};
}

// Each stretch where the voice sounds, as points of tick and note.
Json pitchLineJson(const std::vector<double>& line, const TrackPhrase& phrase, const core::TempoMap& tempo) {
    Json segments = Json::array();
    Json segment = Json::array();
    for (std::size_t step = 0; step < line.size(); step += kPitchStride) {
        if (std::isfinite(line[step])) {
            segment.push_back({{"tick", tempo.secondsToTicks(phrase.start + static_cast<double>(step) * kCurveStep)},
                               {"note", line[step]}});
        } else if (!segment.empty()) {
            segments.push_back(std::exchange(segment, Json::array()));
        }
    }
    if (!segment.empty()) {
        segments.push_back(std::move(segment));
    }
    return segments;
}

Json phrasesJson(Renders& renders, const model::Track& track, const core::TempoMap& tempo) {
    Json phrases = Json::array();
    const TrackStatus statuses = renders.status(track);
    for (const PhraseStatus& status : statuses.phrases) {
        const TrackPhrase& phrase = status.phrase;
        const auto tickAt = [&](double seconds) { return tempo.secondsToTicks(phrase.start + seconds); };
        Json notes = Json::array();
        for (const SungNote& note : phrase.phrase.notes) {
            notes.push_back({{"tick", tickAt(note.start)},
                             {"length", tickAt(note.start + note.length) - tickAt(note.start)},
                             {"pitch", note.pitch},
                             {"lyric", note.lyric}});
        }
        const std::optional<RenderDetails> details =
            status.state == PhraseState::ready ? renderDetails(renders.folder(), status.key) : std::nullopt;
        Json phonemes = Json::array();
        for (const PhonemeTiming& timing : details ? details->phonemes : std::vector<PhonemeTiming>{}) {
            phonemes.push_back({{"phoneme", timing.phoneme},
                                {"tick", tickAt(timing.start)},
                                {"length", tickAt(timing.start + timing.length) - tickAt(timing.start)}});
        }
        Json entry{{"start", phrase.startTick},
                   {"end", phrase.endTick},
                   {"state", kPhraseStateNames.at(static_cast<std::size_t>(status.state))},
                   {"notes", notes},
                   {"pitch", pitchLineJson(details ? details->pitch
                                                   : withPitchOffset(notePitchLine(phrase.phrase), phrase.phrase),
                                           phrase, tempo)},
                   {"phonemes", phonemes}};
        if (!status.error.empty()) {
            entry["error"] = status.error;
        }
        phrases.push_back(std::move(entry));
    }
    const bool rendering =
        statuses.voiceError.empty() && std::ranges::any_of(statuses.phrases, [](const PhraseStatus& status) {
            return status.state == PhraseState::guide || status.state == PhraseState::rendering;
        });
    return {{"track", track.id.value}, {"rendering", rendering}, {"phrases", phrases}};
}

core::Ticks barAtOrBefore(core::Ticks at, const core::TempoMap& tempo) {
    const core::Ticks bar = tempo.ticksPerBar();
    return std::max<core::Ticks>(0, at) / bar * bar;
}

Json addVocal(const app::Registry& registry, app::ProjectController& controller, app::Nav& nav,
              const app::Voices& voices, const Json& params) {
    const model::Document& document = controller.project().document();
    model::Track track;
    track.kind = kVocalKind;
    track.name = app::optionalParam<std::string>(params, "name").value_or("Vocal");
    track.icon = kVocalIcon;
    track.color = static_cast<int>(document.tracks.size() % app::kTrackColors);
    track.audioOut = app::newTrackOutput(registry, controller);
    const VocalSettings settings{.voice = voices.installed().empty() ? std::string{} : voices.installed().front().id,
                                 .language = {}};
    track.data = settingsJson(settings);
    model::MidiClip clip;
    clip.start = barAtOrBefore(controller.positionTicks(), document.tempo);
    clip.length = kNewClipBars * document.tempo.ticksPerBar();
    const model::ClipId clipId = clip.id;
    track.clips.emplace_back(std::move(clip));
    const model::TrackId id = track.id;
    controller.project().addTrack(std::move(track));
    nav.setSelectedTrack(app::qs(id.value));
    nav.setSelectedClips({app::qs(clipId.value)});
    return {{"track", id.value},
            {"clip", clipId.value},
            {"voice", settings.voice},
            {"message", settings.voice.empty() ? "Install a voice with voice.open, then write notes with lyrics in "
                                                 "the new clip"
                                               : "Write notes with lyrics in the new clip"}};
}

Json setVoice(app::ProjectController& controller, const app::Nav& nav, const app::Voices& voices, Renders& renders,
              const Json& params) {
    const model::TrackId id = vocalTrack(controller, nav, params);
    const app::Voice& voice = voices.find(app::param<std::string>(params, "voice"));
    VocalSettings settings = settingsOf(*controller.project().track(id));
    settings.voice = voice.id;
    settings.language = app::optionalParam<std::string>(params, "language").value_or(settings.language);
    app::editTrack(controller, id, "set vocal voice",
                   [&](model::Track& track) { track.data = settingsJson(settings); });
    return statusResult(renders, controller, {id});
}

// Waits while a phrase of an audible vocal track renders, so a render never plays the guide, and refuses a vocal track
// with no voice that sings.
void waitForRenders(Renders& renders, const app::ProjectController& controller) {
    renders.sync();
    const auto audible = [&] {
        return controller.project().document().tracks |
               std::views::filter([](const model::Track& track) { return isVocal(track) && !track.mute; });
    };
    const auto done = [&] {
        return std::ranges::none_of(audible(), [&](const model::Track& track) { return renders.rendering(track); });
    };
    if (!app::processEventsUntil(done, kRenderWait)) {
        throw AppError(
            std::format("the vocal tracks still render after {}, render them with vocal.render first", kRenderWait));
    }
    for (const model::Track& track : audible()) {
        if (std::string error = renders.status(track).voiceError; !error.empty()) {
            throw AppError(error + ", or mute it, before this render");
        }
    }
}

Json renderNow(Renders& renders, const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    const std::vector<model::TrackId> ids = chosenTracks(controller, nav, params);
    for (const model::TrackId& id : ids) {
        renders.retry(*controller.project().track(id));
    }
    renders.sync();
    const auto done = [&] {
        return std::ranges::none_of(
            ids, [&](const model::TrackId& id) { return renders.rendering(*controller.project().track(id)); });
    };
    if (app::optionalParam<bool>(params, "wait").value_or(true) && !app::processEventsUntil(done, kRenderWait)) {
        throw AppError(
            std::format("the vocal phrases still render after {}, wait with vocal.render again", kRenderWait));
    }
    return statusResult(renders, controller, ids);
}

std::vector<engine::SessionError> vocalWarnings(Renders& renders, const model::Document& document) {
    std::vector<engine::SessionError> warnings;
    for (const model::Track& track : document.tracks | std::views::filter(isVocal)) {
        const TrackStatus status = renders.status(track);
        if (!status.voiceError.empty()) {
            warnings.push_back({.trackId = track.id.value, .message = status.voiceError});
        }
        for (const PhraseStatus& phrase : status.phrases) {
            if (phrase.state == PhraseState::failed) {
                warnings.push_back({.trackId = track.id.value,
                                    .message = "Edit the phrase at bar " +
                                               document.tempo.toBarBeatTick(phrase.phrase.startTick).format() +
                                               ", it failed to render: " + phrase.error});
            }
        }
    }
    return warnings;
}

}  // namespace

std::filesystem::path cacheFolder(const QString& profileFolder) {
    return app::profileSubfolder(profileFolder, "vocal", QStandardPaths::CacheLocation);
}

std::unique_ptr<Renders> registerWith(app::Registry& registry, app::ProjectController& controller, app::Nav& nav,
                                      const app::Voices& voices, SingerFactory factory,
                                      const std::filesystem::path& cache) {
    auto renders = std::make_unique<Renders>(controller, voices, std::move(factory), cache);
    Renders& owned = *renders;
    registry.addTrackType({.kind = kVocalKind,
                           .title = "Vocal",
                           .icon = kVocalIcon,
                           .inspectorComponent = "qrc:/qt/qml/Emerick/Vocal/VocalInspector.qml",
                           .pianoRollComponent = "qrc:/qt/qml/Emerick/Vocal/VocalEditor.qml",
                           .routes = app::kNotesToAudioRoutes,
                           .toEngine = [&owned](const model::Track& track, const app::PlaybackContext& context) {
                               return owned.engineTrack(track, context);
                           }});
    registry.addWarnings([&owned](const model::Document& document) { return vocalWarnings(owned, document); });
    registry.addLoadingTracks([&owned](const model::Document& document) {
        return document.tracks |
               std::views::filter([&](const model::Track& track) { return isVocal(track) && owned.rendering(track); }) |
               std::views::transform(&model::Track::id) | std::ranges::to<std::vector>();
    });
    registry.addRenderWait([&owned, &controller](const model::Document&) { waitForRenders(owned, controller); });
    const Json trackSchema{{"type", "string"}};
    registry.addAction(
        {.id = "vocal.add",
         .title = "Add vocal track",
         .description = "Adds a Vocal track that sings the lyrics of its notes with the first installed voice, and an "
                        "empty 4-bar clip at the playhead's bar to write them in.",
         .aliases = {"new vocal track", "singer", "singing voice"},
         .category = "Vocal",
         .schema = {{"properties", {{"name", {{"type", "string"}}}}}},
         .run = [&registry, &controller, &nav,
                 &voices](const Json& params) { return addVocal(registry, controller, nav, voices, params); },
         .menus = {app::kTrackMenu}});
    registry.addAction(
        {.id = "vocal.setVoice",
         .title = "Set vocal voice",
         .description = "Sets the installed voice that sings the vocal track, and with language the language code it "
                        "sings in, such as en or ja; an empty language sings the voice's default.",
         .category = "Vocal",
         .schema = {{"required", {"voice"}},
                    {"properties",
                     {{"track", trackSchema}, {"voice", {{"type", "string"}}}, {"language", {{"type", "string"}}}}}},
         .run = [&controller, &nav, &voices, &owned](const Json& params) {
             return setVoice(controller, nav, voices, owned, params);
         }});
    registry.addAction(
        {.id = "vocal.status",
         .title = "Show vocal renders",
         .description = "Lists the voice of the vocal track, or of every vocal track, and each phrase's start and end "
                        "in ticks with its state: guide while it waits, rendering, ready or failed with the error.",
         .category = "Vocal",
         .schema = {{"properties", {{"track", trackSchema}}}},
         .run =
             [&controller, &nav, &owned](const Json& params) {
                 return statusResult(owned, controller, chosenTracks(controller, nav, params));
             },
         .quiet = true});
    registry.addAction(
        {.id = "vocal.phrases",
         .title = "List vocal phrases",
         .description = "Lists each phrase of the vocal track with its state, its notes, the pitch line it sings as "
                        "one list of tick and note points per stretch where it sounds, and its phonemes once it has "
                        "rendered, and whether a phrase still "
                        "renders.",
         .category = "Vocal",
         .schema = {{"properties", {{"track", trackSchema}}}},
         .run =
             [&controller, &nav, &owned](const Json& params) {
                 return phrasesJson(owned, *controller.project().track(vocalTrack(controller, nav, params)),
                                    controller.project().document().tempo);
             },
         .quiet = true});
    registry.addAction(
        {.id = "vocal.render",
         .title = "Render vocal phrases",
         .description = "Renders the phrases of the vocal track, or of every vocal track, now, trying failed ones "
                        "again, and with wait (the default) returns once every phrase is ready or failed.",
         .category = "Vocal",
         .schema = {{"properties", {{"track", trackSchema}, {"wait", {{"type", "boolean"}}}}}},
         .run = [&controller, &nav, &owned](const Json& params) { return renderNow(owned, controller, nav, params); },
         .menus = {app::kTrackMenu}});
    registerEditorActions(registry, controller, nav, owned);
    return renders;
}

}  // namespace emerick::vocal
