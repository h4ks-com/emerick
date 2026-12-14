#include "editor_actions.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/app/params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/app/variant.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/model/midi_notes.hpp"
#include "emerick/vocal/editor.hpp"
#include "emerick/vocal/plugin.hpp"
#include "emerick/vocal/readings.hpp"
#include "emerick/vocal/track_phrases.hpp"

namespace emerick::vocal {

namespace {

using app::AppError;
using app::Json;

constexpr const char* kPitchToolSetting = "vocal.pitchTool";

// The MIDI clip with id on a vocal track, if there is one.
std::optional<model::ClipRef> vocalClipWithId(const app::ProjectController& controller, const model::ClipId& id) {
    std::optional<model::ClipRef> found = controller.project().findClip(id);
    if (found && found->track->kind == kVocalKind && app::clipTypeOf(*found->clip) == app::ClipType::midi) {
        return found;
    }
    return std::nullopt;
}

std::optional<model::ClipRef> pianoRollVocalClip(const app::ProjectController& controller, const app::Nav& nav) {
    return vocalClipWithId(controller, model::ClipId{nav.pianoRollClip().toStdString()});
}

model::ClipRef vocalClip(const app::ProjectController& controller, const Json& params) {
    if (std::optional<model::ClipRef> found =
            vocalClipWithId(controller, app::clipParam(controller.project(), params))) {
        return *found;
    }
    throw AppError("pass a clip of a vocal track");
}

std::vector<PitchPoint> pointsParam(const Json& params) {
    if (!params.at("points").is_array()) {
        throw AppError("pass points as a list of {tick, cents}");
    }
    std::vector<PitchPoint> points;
    for (const Json& point : params.at("points")) {
        if (!point.is_object() || !point.value("tick", Json{}).is_number_integer() ||
            !point.value("cents", Json{}).is_number()) {
            throw AppError("give each point a whole tick from the clip start and cents");
        }
        const PitchPoint read{.tick = point.at("tick").get<core::Ticks>(), .cents = point.at("cents").get<double>()};
        if (read.tick < 0 || !std::isfinite(read.cents) || std::abs(read.cents) > kMaxPitchCents) {
            throw AppError(std::format("give each point a tick from 0 and cents from -{0} to {0}", kMaxPitchCents));
        }
        points.push_back(read);
    }
    std::ranges::stable_sort(points, {}, &PitchPoint::tick);
    return points;
}

std::vector<PathPoint> pathParam(const Json& params) {
    if (!params.at("path").is_array()) {
        throw AppError("pass path as a list of {tick, note}");
    }
    return params.at("path") | std::views::transform([](const Json& point) {
               if (!point.is_object() || !point.value("tick", Json{}).is_number() ||
                   !point.value("note", Json{}).is_number() || !std::isfinite(point.at("note").get<double>())) {
                   throw AppError("give each path point a tick from the clip start and a note");
               }
               return PathPoint{.tick = std::llround(point.at("tick").get<double>()),
                                .note = point.at("note").get<double>()};
           }) |
           std::ranges::to<std::vector>();
}

// The curve params asks for: points that replace the clip's curve or, with merge, replace it over their range, or a
// drawn path, which always merges.
std::vector<PitchPoint> requestedCurve(const model::MidiClip& clip, const Json& params) {
    if (params.contains("path")) {
        return mergePitchPoints(pitchPointsOf(clip), pathOffset(pathParam(params), model::unrolled(clip).notes));
    }
    if (!params.contains("points")) {
        throw AppError("pass points as a list of {tick, cents}, or path as a list of {tick, note}");
    }
    const std::vector<PitchPoint> points = pointsParam(params);
    return app::optionalParam<bool>(params, "merge").value_or(false) ? mergePitchPoints(pitchPointsOf(clip), points)
                                                                     : points;
}

// Gives the clip the curve, and removes it when it has no points, as one undo step.
Json writeCurve(app::ProjectController& controller, const Json& params, const std::vector<PitchPoint>& points) {
    const model::ClipId clipId = app::clipParam(controller.project(), params);
    controller.project().editTrack(
        vocalClip(controller, params).track->id, points.empty() ? "clear pitch offset" : "set pitch offset",
        [&](model::Track& track) {
            for (model::Clip& clip : track.clips) {
                std::visit(core::Overloaded{[](model::AudioClip&) {},
                                            [&](model::MidiClip& midi) {
                                                if (midi.id != clipId) {
                                                    return;
                                                }
                                                if (!midi.data.is_object()) {
                                                    midi.data = Json::object();
                                                }
                                                midi.data["pitchOffset"] = pitchPointsJson(points);
                                                if (points.empty()) {
                                                    midi.data.erase("pitchOffset");
                                                }
                                                if (midi.data.empty()) {
                                                    midi.data = nullptr;
                                                }
                                            }},
                           clip);
            }
        });
    return {{"clip", clipId.value}, {"points", pitchPointsJson(points)}};
}

Json setPitchOffset(app::ProjectController& controller, const Json& params) {
    const model::ClipRef found = vocalClip(controller, params);
    return writeCurve(controller, params, requestedCurve(std::get<model::MidiClip>(*found.clip), params));
}

Json clearPitchOffset(app::ProjectController& controller, const Json& params) {
    const model::ClipRef found = vocalClip(controller, params);
    const std::optional<core::Ticks> from = app::optionalParam<core::Ticks>(params, "from");
    const std::optional<core::Ticks> to = app::optionalParam<core::Ticks>(params, "to");
    if (from.has_value() != to.has_value()) {
        throw AppError("pass both from and to to clear a range, or neither to clear the whole clip");
    }
    return writeCurve(controller, params,
                      from ? erasePitchPoints(pitchPointsOf(std::get<model::MidiClip>(*found.clip)), *from, *to)
                           : std::vector<PitchPoint>{});
}

std::string singingLanguage(Renders& renders, const model::Track& track) {
    const std::string language = settingsOf(track).language;
    return language.empty() ? renders.status(track).choices.defaultLanguage : language;
}

Json setLyrics(app::ProjectController& controller, const app::Nav& nav, Renders& renders, const Json& params) {
    const model::ClipId clip = app::targetClip(controller, nav, params);
    const std::vector<model::NoteId> ids = app::targetNotes(controller, nav, clip, params, app::AllWhenNone::yes);
    const std::optional<model::ClipRef> vocal = vocalClipWithId(controller, clip);
    const std::vector<std::string> lyrics = lyricsOf(app::param<std::string>(params, "text"),
                                                     vocal ? singingLanguage(renders, *vocal->track) : std::string{});
    if (lyrics.empty()) {
        throw AppError("type the lyrics to sing, words parted by spaces and syllables by hyphens");
    }
    const std::vector<model::Note> chosen =
        app::midiClipOf(controller, clip).notes |
        std::views::filter([&](const model::Note& note) { return std::ranges::contains(ids, note.id); }) |
        std::ranges::to<std::vector>();
    const std::vector<model::Note> ordered = notesInSingingOrder(chosen);
    const std::size_t written = std::min(ordered.size(), lyrics.size());
    app::editNotes(controller, clip, "set lyrics", [&](model::MidiClip& edited) {
        for (std::size_t index = 0; index < written; ++index) {
            app::forNotes(edited, {ordered[index].id}, [&](model::Note& note) { note.lyric = lyrics[index]; });
        }
    });
    Json result = app::notesResult(controller, clip, ids);
    result["written"] = written;
    result["unused"] = lyrics | std::views::drop(written) | std::ranges::to<std::vector>();
    return result;
}

// The tick to play from: the first selected note of a vocal clip in the piano roll, else the playhead.
core::Ticks playFrom(const app::ProjectController& controller, const app::Nav& nav, const model::TrackId& track) {
    const std::optional<model::ClipRef> found = pianoRollVocalClip(controller, nav);
    if (found && found->track->id == track) {
        const auto& midi = std::get<model::MidiClip>(*found->clip);
        const auto selected = midi.notes | std::views::filter([&](const model::Note& note) {
                                  return nav.selectedNotes().contains(app::qs(note.id.value));
                              }) |
                              std::views::transform(&model::Note::start) | std::ranges::to<std::vector>();
        if (!selected.empty()) {
            return midi.start + std::ranges::min(selected);
        }
    }
    return controller.positionTicks();
}

// The piano roll's vocal track, else the one vocalTrack picks.
model::TrackId playedTrack(const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    const std::optional<model::ClipRef> found = pianoRollVocalClip(controller, nav);
    if (found && !params.contains("track")) {
        return found->track->id;
    }
    return vocalTrack(controller, nav, params);
}

Json playPhrase(app::ProjectController& controller, const app::Nav& nav, Renders& renders, const Json& params) {
    const model::TrackId track = playedTrack(controller, nav, params);
    const core::Ticks at = playFrom(controller, nav, track);
    const std::vector<PhraseStatus> phrases = renders.status(*controller.project().track(track)).phrases;
    if (phrases.empty()) {
        throw AppError("write notes with lyrics on the vocal track first");
    }
    const auto under =
        std::ranges::find_if(phrases, [&](const PhraseStatus& phrase) { return at < phrase.phrase.endTick; });
    const TrackPhrase& phrase = under == phrases.end() ? phrases.back().phrase : under->phrase;
    controller.locate(phrase.startTick);
    if (!controller.playing()) {
        controller.play();
    }
    Json result = app::transportState(controller);
    result["phrase"] = {{"start", phrase.startTick}, {"end", phrase.endTick}};
    return result;
}

std::vector<model::ClipId> vocalClips(const app::ProjectController& controller, const app::Nav& nav,
                                      const Json& params) {
    std::vector<model::ClipId> clips =
        app::targetClips(controller, nav, params) |
        std::views::filter([&](const model::ClipId& clip) { return vocalClipWithId(controller, clip).has_value(); }) |
        std::ranges::to<std::vector>();
    if (clips.empty()) {
        throw AppError("pass a clip of a vocal track");
    }
    return clips;
}

Json clearPitchOffsets(app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    Json cleared = Json::array();
    controller.project().group("clear pitch offset", [&] {
        for (const model::ClipId& clip : vocalClips(controller, nav, params)) {
            Json one = params;
            one["clip"] = clip.value;
            cleared.push_back(clearPitchOffset(controller, one));
        }
    });
    return cleared.size() == 1 ? cleared.front() : Json{{"clips", cleared}};
}

void registerPitchActions(app::Registry& registry, app::ProjectController& controller, const app::Nav& nav) {
    const Json clipSchema{{"type", "string"}};
    const Json tickSchema{{"type", "integer"}};
    registry.addAction(
        {.id = "vocal.setPitchOffset",
         .title = "Set vocal pitch offset",
         .description =
             "Sets the pitch offset curve of a vocal clip, which the singer adds to the pitch it sings, linearly "
             "between "
             "points and flat past the first and last, as one undo step. Points, each a tick from the clip start and "
             "cents, replace the curve, or with merge only its points over their range. A path, each point a tick from "
             "the clip start and a fractional MIDI note, draws the offset from the pitch of the note under each point "
             "and replaces the curve over its range, as the piano roll's pitch tool does.",
         .category = "Vocal",
         .schema = {{"required", {"clip"}},
                    {"properties",
                     {{"clip", clipSchema},
                      {"points",
                       {{"type", "array"},
                        {"items",
                         {{"type", "object"},
                          {"properties", {{"tick", tickSchema}, {"cents", {{"type", "number"}}}}}}}}},
                      {"merge", {{"type", "boolean"}}},
                      {"path",
                       {{"type", "array"},
                        {"items",
                         {{"type", "object"},
                          {"properties", {{"tick", {{"type", "number"}}}, {"note", {{"type", "number"}}}}}}}}}}}},
         .run = [&controller](const Json& params) { return setPitchOffset(controller, params); }});
    registry.addAction(
        {.id = "vocal.clearPitchOffset",
         .title = "Clear vocal pitch offset",
         .description =
             "Removes the pitch offset curve of a vocal clip, else of every selected vocal clip, or with from and to, "
             "ticks from the clip start, only over that range, as one undo step.",
         .category = "Vocal",
         .appliesTo = [&controller, &nav](const Json& params) { return !vocalClips(controller, nav, params).empty(); },
         .schema = {{"properties", {{"clip", clipSchema}, {"from", tickSchema}, {"to", tickSchema}}}},
         .run = [&controller, &nav](const Json& params) { return clearPitchOffsets(controller, nav, params); },
         .menus = {app::kClipContextMenu}});
}

}  // namespace

void registerEditorActions(app::Registry& registry, app::ProjectController& controller, app::Nav& nav,
                           Renders& renders) {
    registerPitchActions(registry, controller, nav);
    registry.addSetting({.id = kPitchToolSetting,
                         .title = "Pitch tool",
                         .aliases = {"draw pitch", "pitch curve"},
                         .category = "Settings / Editing",
                         .type = app::SettingType::Boolean,
                         .defaultValue = false,
                         .hint = "Drag over a vocal clip's notes in the piano roll to draw how far the singer bends "
                                 "their pitch; Alt-drag erases it",
                         .location = "settings.general"});
    registry.addAction(
        {.id = "vocal.togglePitchTool",
         .title = "Draw pitch",
         .aliases = {"pitch tool", "pitch curve", "bend vocal pitch"},
         .category = "Vocal",
         .run = [&registry](const Json&) {
             return Json{{"pitchTool", registry.setSetting(kPitchToolSetting,
                                                           !registry.settingValue(kPitchToolSetting).get<bool>())}};
         }});
    registry.addAction(
        {.id = "vocal.setLyrics",
         .title = "Type lyrics",
         .description = "Writes text onto the selected notes, or every note of the clip when none is selected, in time "
                        "order as one undo step. Spaces part the words, and a word with hyphens such as hel-lo sings "
                        "the whole word on its first note and \"+\" on each later syllable; a word that starts with "
                        "\"+\", or is \"-\", stays as typed. On a track that sings zh each Chinese character takes its "
                        "own note, and a word with kana, or with kanji on a track that sings ja, sings a note per mora "
                        "of its reading with っ on the note before, the same way as a hyphenated word. Notes past the "
                        "text keep "
                        "their lyrics, and the result lists the words left over.",
         .aliases = {"lyrics", "write lyrics", "sing words"},
         .category = "Vocal",
         .schema = {{"required", {"text"}},
                    {"properties",
                     {{"clip", {{"type", "string"}}},
                      {"notes", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                      {"text", {{"type", "string"}}}}}},
         .run = [&controller, &nav, &renders](const Json& params) {
             return setLyrics(controller, nav, renders, params);
         }});
    registry.addAction(
        {.id = "vocal.spell",
         .title = "Spell lyrics",
         .description =
             "Returns text as a singer reads it in language, the same reading a vocal track sings. In ja each run of "
             "words parted by spaces reads as hiragana, one kana per mora, with kanji read as words, the particles は "
             "and へ as わ and え, を as お and ー as the vowel it holds. In zh each Chinese character reads as "
             "toneless "
             "pinyin with ü as v, parted by spaces, with the characters of its line around it. Line breaks stay, lines "
             "that start with \"[\" stay as written, and text in any other language comes back as written.",
         .aliases = {"read lyrics", "kana", "pinyin"},
         .category = "Vocal",
         .schema = {{"required", {"text", "language"}},
                    {"properties", {{"text", {{"type", "string"}}}, {"language", {{"type", "string"}}}}}},
         .run = [](const Json& params) {
             return Json{{"text", spelledLyrics(app::param<std::string>(params, "text"),
                                                app::param<std::string>(params, "language"))}};
         }});
    registry.addAction(
        {.id = "vocal.playPhrase",
         .title = "Play phrase",
         .description =
             "Plays from the start of the vocal phrase under the first selected note in the piano roll, else "
             "under the playhead, or the next phrase after it.",
         .aliases = {"listen to phrase", "play vocal phrase"},
         .category = "Vocal",
         .schema = {{"properties", {{"track", {{"type", "string"}}}}}},
         .run = [&controller, &nav, &renders](const Json& params) {
             return playPhrase(controller, nav, renders, params);
         }});
}

}  // namespace emerick::vocal
