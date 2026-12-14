#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/model/mishits.hpp"
#include "emerick/model/sustain.hpp"

namespace emerick::app {

namespace {

constexpr std::array<std::pair<std::string_view, model::SustainMode>, 2> kSustainModes{
    {{"pedal", model::SustainMode::pedal}, {"legato", model::SustainMode::legato}}};

std::size_t sustainModeIndex(const std::string& name) {
    const auto names = kSustainModes | std::views::keys | std::ranges::to<std::vector>();
    return choiceIndex(name, names, name, "pass pedal or legato");
}

Json bakeSustain(ProjectController& controller, const Nav& nav, const Json& params) {
    const model::ClipId clip = targetClip(controller, nav, params);
    const auto mode = param<std::string>(params, "mode");
    const model::SustainOptions options{
        .mode = kSustainModes.at(sustainModeIndex(mode)).second,
        .overlap = std::max<core::Ticks>(
            0, optionalParam<core::Ticks>(params, "overlapTicks").value_or(model::kDefaultSustainOverlap)),
        .retriggerGap = std::max<core::Ticks>(
            0, optionalParam<core::Ticks>(params, "retriggerGapTicks").value_or(model::kDefaultRetriggerGap))};
    model::SustainResult result;
    editNotes(controller, clip, "bake sustain",
              [&](model::MidiClip& edited) { result = model::bakeSustain(edited, options); });
    Json state = notesResult(controller, clip, {});
    state["message"] = std::format("Changed {} {}", result.notesChanged, result.notesChanged == 1 ? "note" : "notes");
    state["notesChanged"] = result.notesChanged;
    state["pedalEventsRemoved"] = result.pedalEventsRemoved;
    return state;
}

Json mishitsJson(const model::MidiClip& clip, const core::TempoMap& tempo, int sectionBars) {
    const model::MishitOptions options{.sectionLength = sectionBars * tempo.ticksPerBar()};
    const std::vector<model::Mishit> found = model::findMishits(clip, options);
    return {{"clip", clip.id.value},
            {"mishits", found | std::views::transform([&](const model::Mishit& mishit) {
                            return Json{{"note", mishit.note.value},
                                        {"start", mishit.start},
                                        {"position", tempo.toBarBeatTick(clip.start + mishit.start).format()},
                                        {"pitch", mishit.pitch},
                                        {"reasons", mishit.reasons | std::views::transform(model::mishitReasonName) |
                                                        std::ranges::to<std::vector<std::string>>()}};
                        }) | std::ranges::to<Json::array_t>()}};
}

Json findMishits(const ProjectController& controller, const Nav& nav, const Json& params) {
    const int sectionBars = optionalParam<int>(params, "sectionBars").value_or(0);
    if (params.contains("sectionBars") && sectionBars < 1) {
        throw AppError("sectionBars must be 1 or more");
    }
    const model::Project& project = controller.project();
    const core::TempoMap& tempo = project.document().tempo;
    Json clips = Json::array();
    if (params.contains("track")) {
        for (const model::MidiClip* clip : unmutedMidiClips(project, params)) {
            clips.push_back(mishitsJson(*clip, tempo, sectionBars));
        }
    } else {
        clips.push_back(mishitsJson(midiClipOf(controller, targetClip(controller, nav, params)), tempo, sectionBars));
    }
    const std::size_t total = std::ranges::fold_left(
        clips | std::views::transform([](const Json& clip) { return clip.at("mishits").size(); }), std::size_t{0},
        std::plus{});
    return {{"message", std::format("{} possible mishits", total)}, {"clips", std::move(clips)}};
}

}  // namespace

void registerMidiCleanupActions(Registry& registry, ProjectController& controller, Nav& nav) {
    registry.addAction(
        {.id = "midi.bakeSustain",
         .title = "Bake sustain into note lengths",
         .description =
             "Writes sustain into the clip's note lengths as one undo step. With mode pedal, every note released "
             "while its channel's sustain pedal (CC 64) is down lasts until the pedal comes up, and the pedal events "
             "are removed. With mode legato, each chord rings until the next chord starts plus overlapTicks and each "
             "bass note until the next bass note starts; a single note, or the lowest note of a chord an octave or "
             "more "
             "under the rest, is a bass note. Both modes end a note retriggerGapTicks before the same pitch starts "
             "again. Returns how many notes changed.",
         .aliases = {"apply sustain pedal", "legato notes", "pedal to note length"},
         .category = "MIDI",
         .schema = {{"required", {"mode"}},
                    {"properties",
                     {{"clip", {{"type", "string"}}},
                      {"mode",
                       {{"type", "string"},
                        {"enum", kSustainModes | std::views::keys | std::ranges::to<std::vector<std::string>>()}}},
                      {"overlapTicks", {{"type", "integer"}, {"minimum", 0}}},
                      {"retriggerGapTicks", {{"type", "integer"}, {"minimum", 0}}}}}},
         .run = [&controller, &nav](const Json& params) { return bakeSustain(controller, nav, params); },
         .menus = {kEditMenu},
         .submenu =
             [] {
                 return std::vector<MenuChoice>{
                     {.id = "pedal", .title = "Pedal to note lengths", .params = {{"mode", "pedal"}}},
                     {.id = "legato", .title = "Legato", .params = {{"mode", "legato"}}},
                 };
             },
         .pickedParams = {"mode"},
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "midi.findMishits",
         .title = "Find mishit notes",
         .description =
             "Lists notes that look like wrong keys or weak hits, with the reasons, and changes nothing. Reasons: "
             "differsFromRepeats (with sectionBars, the other repeats of the section play another pitch at the same "
             "spot), tooShort (under a sixteenth of a beat), tooSoft (25 or more under the median velocity of the "
             "chord struck with it), doubleStruck (the same pitch struck again within an eighth of a beat) and "
             "neighbourKey (a semitone from a louder note struck with it). Notes that most other repeats play the "
             "same way count as intended for tooShort, tooSoft and neighbourKey. Each entry has the note id, its start "
             "in ticks and its "
             "position, so midi.moveNotes, midi.resizeNotes, midi.setVelocity or midi.deleteNotes can fix it. Pass "
             "clip, or track for each of its unmuted MIDI clips, and sectionBars as the length of a repeating section.",
         .aliases = {"wrong notes", "find mistakes", "check played notes"},
         .category = "MIDI",
         .schema = {{"properties",
                     {{"clip", {{"type", "string"}}},
                      {"track", {{"type", "string"}}},
                      {"sectionBars", {{"type", "integer"}, {"minimum", 1}}}}}},
         .run = [&controller, &nav](const Json& params) { return findMishits(controller, nav, params); },
         .menus = {kTrackMenu},
         .display = ResultDisplay::dialog});
}

}  // namespace emerick::app
