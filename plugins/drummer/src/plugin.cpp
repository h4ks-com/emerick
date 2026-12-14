#include "emerick/drummer/plugin.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/track_routes.hpp"
#include "emerick/app/track_rows.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/core/time.hpp"
#include "emerick/drummer/device.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/region.hpp"
#include "emerick/engine/session.hpp"
#include "emerick/model/clip_edit.hpp"
#include "emerick/model/document.hpp"
#include "emerick/model/midi_notes.hpp"
#include "regions.hpp"

namespace emerick::drummer {

namespace {

using app::AppError;
using app::Json;

constexpr int kNewRegionBars = 8;

core::Ticks barAtOrBefore(core::Ticks at, const core::TempoMap& tempo) {
    const core::Ticks bar = tempo.ticksPerBar();
    return std::max<core::Ticks>(0, at) / bar * bar;
}

bool holdsRegion(const model::Clip& clip) {
    return std::visit(core::Overloaded{[](const model::AudioClip&) { return false; },
                                       [](const model::MidiClip& midi) { return isRegion(midi); }},
                      clip);
}

// The track as the engine plays it: its MIDI clips, and in place of its regions the performance they render.
engine::Track playedTrack(Drummer& drummer, const model::Track& track, const core::TempoMap& tempo) {
    model::Track played = track;
    std::erase_if(played.clips, holdsRegion);
    const std::vector<DrumNote> notes = drummer.notes(track, tempo);
    if (!notes.empty()) {
        model::MidiClip performance;
        performance.length = std::ranges::max(notes, {}, &DrumNote::at).at + notes.back().length + 1;
        performance.notes = notes | std::views::transform([](const DrumNote& note) {
                                return model::Note{.pitch = note.note,
                                                   .velocity = note.velocity,
                                                   .start = note.at,
                                                   .length = note.length,
                                                   .channel = note.channel,
                                                   .lyric = {}};
                            }) |
                            std::ranges::to<std::vector>();
        played.clips.emplace_back(std::move(performance));
    }
    return app::midiEngineTrack(played);
}

model::TrackId drummerTrack(const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    if (params.contains("track")) {
        const model::TrackId id = app::targetTrack(controller, nav, params);
        const model::Track& track = *controller.project().track(id);
        if (!playsDrummer(track)) {
            throw AppError("track " + track.name + " plays no Drummer, run drummer.add first");
        }
        return id;
    }
    const auto drummers = controller.project().document().tracks | std::views::filter(playsDrummer) |
                          std::views::transform(&model::Track::id) | std::ranges::to<std::vector>();
    if (drummers.empty()) {
        throw AppError("add a drummer with drummer.add first");
    }
    if (drummers.size() > 1) {
        throw AppError("pass track, the project has " + std::to_string(drummers.size()) + " drummers");
    }
    return drummers.front();
}

// At the playhead's bar when the region fits there, else at the first bar after the track's last clip.
core::Ticks freeBar(const model::Track& track, const core::TempoMap& tempo, core::Ticks playhead, core::Ticks length) {
    const core::Ticks at = barAtOrBefore(playhead, tempo);
    const auto overlaps = [&](const model::Clip& clip) {
        return model::clipStart(clip) < at + length && model::clipEnd(clip) > at;
    };
    if (std::ranges::none_of(track.clips, overlaps)) {
        return at;
    }
    const core::Ticks bar = tempo.ticksPerBar();
    const core::Ticks last = std::ranges::max(track.clips | std::views::transform(model::clipEnd));
    return (last + bar - 1) / bar * bar;
}

model::ClipId addRegion(app::ProjectController& controller, const model::TrackId& track, core::Ticks at, int bars) {
    model::MidiClip region = newRegion(at, bars, controller.project().document().tempo.meter);
    const model::ClipId id = region.id;
    app::editTrack(controller, track, "add drummer region",
                   [&](model::Track& edited) { edited.clips.emplace_back(std::move(region)); });
    return id;
}

Json addDrummer(app::Registry& registry, app::ProjectController& controller) {
    model::Track drummer;
    drummer.kind = kDrummerKind;
    drummer.name = "Drummer";
    drummer.icon = kDrummerIcon;
    const model::TrackId id = drummer.id;
    model::TrackId drums;
    model::ClipId region;
    controller.project().group("add drummer", [&] {
        drummer.color = static_cast<int>(controller.project().document().tracks.size() % app::kTrackColors);
        controller.project().addTrack(std::move(drummer));
        registry.run("instrument.load", {{"track", id.value}, {"plugin", std::string{kDrummerPluginId}}});
        region =
            addRegion(controller, id, barAtOrBefore(controller.positionTicks(), controller.project().document().tempo),
                      kNewRegionBars);
        drums = model::TrackId{registry.run("track.addMidi", {{"name", "Drums"}}).at("id")};
        registry.run("track.setMidiIn", {{"track", drums.value}, {"sourceTrack", id.value}});
        app::editTrack(controller, drums, "set up drums", [](model::Track& track) {
            track.icon = kDrummerIcon;
            track.armed = false;
            track.monitor = false;
        });
        registry.run("instrument.load", {{"track", drums.value}, {"plugin", app::kGeneralMidiPluginId}});
    });
    return {{"drummer", id.value},
            {"drums", drums.value},
            {"region", region.value},
            {"message", "Added a drummer playing General MIDI drums"}};
}

// The regions to convert: every region of the track param's drummer, else the regions selected or named on any drummer
// track, else every region of the project's one drummer.
std::vector<RegionRef> regionsToConvert(const app::ProjectController& controller, const app::Nav& nav,
                                        const Json& params) {
    std::vector<RegionRef> chosen =
        params.contains("track") ? std::vector<RegionRef>{} : regionsIn(controller, nav, params);
    if (!chosen.empty()) {
        return chosen;
    }
    const model::TrackId id = drummerTrack(controller, nav, params);
    for (const model::Clip& clip : controller.project().track(id)->clips) {
        if (holdsRegion(clip)) {
            chosen.push_back({.track = id, .clip = model::clipId(clip)});
        }
    }
    if (chosen.empty()) {
        throw AppError("track " + controller.project().track(id)->name +
                       " holds no regions to convert, add one with drummer.addRegion");
    }
    return chosen;
}

// Each region turns into a MIDI clip in its place that holds the notes it played, which still counts as a neighbor
// of the regions around it, so they go on playing as they did.
Json convertToMidi(Drummer& drummer, app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    const std::vector<RegionRef> chosen = regionsToConvert(controller, nav, params);
    const std::set<std::string> tracks =
        chosen | std::views::transform([](const RegionRef& region) { return region.track.value; }) |
        std::ranges::to<std::set>();
    controller.project().group("convert drummer to MIDI", [&] {
        for (const std::string& trackId : tracks) {
            const model::TrackId id{trackId};
            const std::vector<DrumNote> notes =
                drummer.notes(*controller.project().track(id), controller.project().document().tempo);
            app::editTrack(controller, id, "convert drummer to MIDI", [&](model::Track& track) {
                for (model::Clip& clip : track.clips) {
                    std::visit(core::Overloaded{[](model::AudioClip&) {},
                                                [&](model::MidiClip& midi) {
                                                    const bool converting =
                                                        std::ranges::any_of(chosen, [&](const RegionRef& region) {
                                                            return region.track == id && region.clip == midi.id;
                                                        });
                                                    if (!converting) {
                                                        return;
                                                    }
                                                    const core::Ticks end = midi.start + model::clipSpan(midi);
                                                    midi.notes.clear();
                                                    for (const DrumNote& note : notes) {
                                                        if (note.at >= midi.start && note.at < end) {
                                                            midi.notes.push_back({.pitch = note.note,
                                                                                  .velocity = note.velocity,
                                                                                  .start = note.at - midi.start,
                                                                                  .length = note.length,
                                                                                  .channel = note.channel,
                                                                                  .lyric = {}});
                                                        }
                                                    }
                                                    midi.length = end - midi.start;
                                                    midi.loopLength = 0;
                                                    midi.data = nullptr;
                                                }},
                               clip);
                }
            });
        }
    });
    return {{"regions", chosen.size()},
            {"message", "Converted " + std::to_string(chosen.size()) + " drummer regions to MIDI"}};
}

// A bundle without its pattern library renders no drums, so we show why on the track.
std::vector<engine::SessionError> drummerWarnings(Drummer& drummer, const model::Document& document) {
    std::vector<engine::SessionError> warnings;
    for (const model::Track& track : document.tracks | std::views::filter(playsDrummer)) {
        const std::optional<model::PluginSlot>& slot = track.instrument;
        const std::filesystem::path bundle{slot ? slot->bundle : std::string{}};
        if (slot && drummer.library(bundle) == nullptr) {
            warnings.push_back({.trackId = track.id.value,
                                .message = "Reinstall Emerick, the Drummer's pattern library " +
                                           libraryInBundle(bundle).string() + " is missing or damaged"});
        }
    }
    return warnings;
}

Json namedChoices(std::span<const std::string_view> names, std::span<const std::string_view> titles) {
    Json choices = Json::array();
    for (std::size_t at = 0; at < names.size(); ++at) {
        choices.push_back({{"name", names[at]}, {"title", titles[at]}});
    }
    return choices;
}

Json regionInfo(const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    std::vector<RegionRef> regions = regionsIn(controller, nav, params);
    if (const auto track = app::optionalParam<std::string>(params, "track")) {
        std::erase_if(regions, [&](const RegionRef& region) { return region.track.value != *track; });
    }
    if (regions.empty()) {
        return Json::object();
    }
    return {{"clip", regions.front().clip.value},
            {"track", regions.front().track.value},
            {"settings", settingsToJson(regionSettings(controller.project().document(), regions.front()))},
            {"styles", namedChoices(kStyleNames, kStyleTitles)},
            {"rightHands", namedChoices(kRightHandNames, kRightHandTitles)},
            {"feels", namedChoices(kFeelNames, kFeelTitles)},
            {"pieces", namedChoices(kKitPieceNames, kKitPieceTitles)}};
}

Json regionSchema() {
    const Json unit{{"type", "number"}, {"minimum", 0}, {"maximum", 1}};
    return {{"properties",
             {{"clip", {{"type", "string"}}},
              {"style", {{"type", "string"}, {"description", "a style such as Rock, Funk or Jazz"}}},
              {"complexity", unit},
              {"loudness", unit},
              {"fillAmount", unit},
              {"fillBars", {{"type", "integer"}, {"minimum", 1}, {"maximum", 2}}},
              {"rightHand", {{"type", "string"}, {"enum", kRightHandNames}}},
              {"feel", {{"type", "string"}, {"enum", kFeelNames}}},
              {"swing", {{"type", "number"}, {"minimum", kMinRegionSwing}, {"maximum", kMaxRegionSwing}}},
              {"humanize", unit},
              {"seed", {{"type", "integer"}, {"minimum", 1}, {"maximum", kMaxSeed}}},
              {"piece", {{"type", "string"}, {"description", "a kit piece such as kick or snare, for on and level"}}},
              {"on", {{"type", "boolean"}}},
              {"level", unit}}}};
}

// A menu shows a drummer action only on a drummer track, or on selected clips that hold drummer regions.
bool onDrummer(const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    if (params.contains("track")) {
        return playsDrummer(*controller.project().track(app::targetTrack(controller, nav, params)));
    }
    return !regionsIn(controller, nav, params).empty();
}

void registerRegionActions(app::Registry& registry, app::ProjectController& controller, app::Nav& nav) {
    const auto appliesToDrummer = [&controller, &nav](const Json& params) {
        return onDrummer(controller, nav, params);
    };
    registry.addAction(
        {.id = "drummer.addRegion",
         .title = "Add drummer region",
         .description = "Adds a region of bars bars (8 by default) to the drummer track at at, else at the playhead "
                        "when the region fits there, else after the track's last clip; the drummer plays a "
                        "performance of its own in it.",
         .aliases = {"new drummer region", "drummer region"},
         .category = "Drummer",
         .appliesTo =
             [appliesToDrummer](const Json& params) { return !params.contains("track") || appliesToDrummer(params); },
         .schema = {{"properties",
                     {{"track", {{"type", "string"}}},
                      {"at", Json::object()},
                      {"bars", {{"type", "integer"}, {"minimum", 1}}}}}},
         .run =
             [&controller, &nav](const Json& params) {
                 const model::TrackId track = drummerTrack(controller, nav, params);
                 const core::TempoMap& tempo = controller.project().document().tempo;
                 const int bars = app::optionalParam<int>(params, "bars").value_or(kNewRegionBars);
                 const core::Ticks at = app::optionalPosition(params, "at", tempo)
                                            .value_or(freeBar(*controller.project().track(track), tempo,
                                                              controller.positionTicks(), bars * tempo.ticksPerBar()));
                 if (bars < 1 || at < 0) {
                     throw AppError("pass bars from 1 and at from bar 1");
                 }
                 return app::clipResult(controller, addRegion(controller, track, at, bars));
             },
         .menus = {app::kTrackMenu, app::kLaneContextMenu}});
    registry.addAction({.id = "drummer.setRegion",
                        .title = "Set drummer region",
                        .description = "Sets what the selected drummer regions, or clip, play: the style, "
                                       "complexity, loudness, fills, right hand, feel, swing, humanize, seed, and with "
                                       "piece a kit piece's on and level, as one undo step.",
                        .aliases = {"drummer settings", "region settings"},
                        .category = "Drummer",
                        .appliesTo = appliesToDrummer,
                        .schema = regionSchema(),
                        .run =
                            [&controller, &nav](const Json& params) {
                                const std::vector<RegionRef> regions = targetRegions(controller, nav, params);
                                controller.project().group("set drummer region", [&] {
                                    for (const RegionRef& region : regions) {
                                        editRegion(controller, region, "set drummer region",
                                                   [&](Settings& settings) { applyParams(settings, params); });
                                    }
                                });
                                return regionInfo(controller, nav, params);
                            },
                        .menus = {app::kClipContextMenu}});
    registry.addAction({.id = "drummer.regenerate",
                        .title = "Regenerate drummer region",
                        .description = "Gives the selected drummer regions, or clip, a new seed, so the drummer "
                                       "plays them anew.",
                        .aliases = {"new drummer performance", "reroll drums"},
                        .category = "Drummer",
                        .appliesTo = appliesToDrummer,
                        .schema = {{"properties", {{"clip", {{"type", "string"}}}}}},
                        .run =
                            [&controller, &nav](const Json& params) {
                                const std::vector<RegionRef> regions = targetRegions(controller, nav, params);
                                controller.project().group("regenerate drummer region", [&] {
                                    for (const RegionRef& region : regions) {
                                        editRegion(controller, region, "regenerate drummer region",
                                                   [](Settings& settings) { settings.seed = freshSeed(); });
                                    }
                                });
                                return regionInfo(controller, nav, params);
                            },
                        .menus = {app::kClipContextMenu}});
    registry.addAction({.id = "drummer.region",
                        .title = "Show drummer region",
                        .description = "Lists what the selected drummer region, or clip, plays, with the styles, "
                                       "right hands and kit pieces it can take, or nothing when track names another "
                                       "track.",
                        .category = "Drummer",
                        .schema = {{"properties", {{"clip", {{"type", "string"}}}, {"track", {{"type", "string"}}}}}},
                        .run = [&controller, &nav](const Json& params) { return regionInfo(controller, nav, params); },
                        .quiet = true});
}

}  // namespace

std::vector<DrumNote> Drummer::notes(const model::Track& track, const core::TempoMap& tempo) {
    const Library* loaded = track.instrument ? library(track.instrument->bundle) : nullptr;
    if (loaded == nullptr) {
        return {};
    }
    return performanceNotes(walks_.events(*loaded, regionsOf(track), tempo.meter, tempo.bpm));
}

const Library* Drummer::library(const std::filesystem::path& bundle) {
    const std::scoped_lock lock(mutex_);
    auto found = libraries_.find(bundle);
    if (found == libraries_.end()) {
        std::optional<Library> loaded;
        try {
            loaded = loadLibrary(libraryInBundle(bundle));
        } catch (const LibraryError&) {
            loaded.reset();
        }
        found = libraries_.emplace(bundle, std::move(loaded)).first;
    }
    return found->second ? &*found->second : nullptr;
}

std::unique_ptr<Drummer> registerWith(app::Registry& registry, app::ProjectController& controller, app::Nav& nav) {
    auto drummer = std::make_unique<Drummer>();
    Drummer& played = *drummer;
    registry.addTrackType({.kind = kDrummerKind,
                           .title = "Drummer",
                           .icon = kDrummerIcon,
                           .inspectorComponent = "qrc:/qt/qml/Emerick/Drummer/DrummerInspector.qml",
                           .routes = app::kMidiRoutes,
                           .toEngine = [&played](const model::Track& track, const app::PlaybackContext& context) {
                               return playedTrack(played, track, context.tempo);
                           }});
    registry.addWarnings([&played](const model::Document& document) { return drummerWarnings(played, document); });
    registry.addAction({.id = "drummer.add",
                        .title = "Add drummer track",
                        .description = "Adds a Drummer track with one 8-bar region at the playhead, which plays real "
                                       "drummers' grooves, and a Drums track that plays it through General MIDI.",
                        .aliases = {"new drummer", "drum track", "virtual drummer"},
                        .category = "Tracks",
                        .run = [&registry, &controller](const Json&) { return addDrummer(registry, controller); },
                        .menus = {app::kTrackMenu}});
    registry.addAction(
        {.id = "drummer.toMidi",
         .title = "Convert drummer to MIDI",
         .description = "Turns every region of the drummer track param, else the selected drummer regions or clip, "
                        "else every region of the project's drummer, into a MIDI clip in its place that holds the "
                        "notes it played, as one undo step.",
         .aliases = {"drummer to midi", "bounce drummer", "render drums to midi"},
         .category = "Drummer",
         .appliesTo = [&controller, &nav](const Json& params) { return onDrummer(controller, nav, params); },
         .schema = {{"properties", {{"track", {{"type", "string"}}}, {"clip", {{"type", "string"}}}}}},
         .run = [&played, &controller,
                 &nav](const Json& params) { return convertToMidi(played, controller, nav, params); },
         .menus = {app::kTrackMenu, app::kClipContextMenu}});
    registerRegionActions(registry, controller, nav);
    return drummer;
}

}  // namespace emerick::drummer
