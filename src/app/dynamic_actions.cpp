#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/dynamic_export.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/app/project_view.hpp"
#include "emerick/app/seam_check.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/stem_export.hpp"
#include "emerick/core/join.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

namespace {

constexpr double kDefaultSeconds = 30;

struct SendEvent {
    std::string event;
};

struct SetParam {
    std::string id;
    float value = 0.0F;
};

// What the simulation does when the output reaches at.
struct Cue {
    engine::Frames at = 0;
    std::variant<SendEvent, SetParam> what;
};

std::vector<Json> entriesParam(const Json& params, const std::string& key, const std::string& shape) {
    const Json entries = params.value(key, Json::array());
    if (!entries.is_array()) {
        throw AppError("give " + key + " as a list of " + shape);
    }
    return entries.get<std::vector<Json>>();
}

engine::Frames atFrames(const Json& entry, const std::string& shape, const core::TempoMap& tempo, double sampleRate) {
    if (!entry.is_object()) {
        throw AppError("give each entry as " + shape + ", not " + entry.dump());
    }
    const auto at = entry.find("at");
    const double seconds = at != entry.end() && at->is_number()
                               ? at->get<double>()
                               : tempo.ticksToSeconds(positionParam(entry, "at", tempo));
    if (seconds < 0) {
        throw AppError("give each at from 0 on");
    }
    return std::llround(seconds * sampleRate);
}

std::vector<Cue> cuesParam(const Json& params, const model::Document& document, double sampleRate) {
    std::vector<Cue> cues;
    for (const Json& entry : entriesParam(params, "events", "{at, event}")) {
        cues.push_back({.at = atFrames(entry, "{at, event}", document.tempo, sampleRate),
                        .what = SendEvent{param<std::string>(entry, "event")}});
    }
    for (const Json& entry : entriesParam(params, "paramChanges", "{at, param, value}")) {
        const auto idOrName = param<std::string>(entry, "param");
        const model::GameParam& game = findByIdOrName(document.gameParams, idOrName, "game parameter");
        cues.push_back({.at = atFrames(entry, "{at, param, value}", document.tempo, sampleRate),
                        .what = SetParam{.id = game.id.value,
                                         .value = static_cast<float>(
                                             checkedGameValue(game, "value", param<double>(entry, "value")))}});
    }
    std::ranges::stable_sort(cues, {}, &Cue::at);
    return cues;
}

struct TimelineEntry {
    engine::Frames at = 0;
    const model::Marker* part = nullptr;
};

// Sends the events as part.event does and sets the game parameters when the output reaches them, and notes which part
// plays from when by where the playhead stands after each block.
class Playthrough {
public:
    Playthrough(const model::Document& document, double sampleRate, std::vector<Cue> cues)
        : document_(&document), sampleRate_(sampleRate), cues_(std::move(cues)) {}

    engine::Frames cue(engine::Engine& engine, engine::Frames at) {
        note(engine, at);
        if (next_ < cues_.size() && cues_[next_].at <= at) {
            std::visit(core::Overloaded{[&](const SendEvent& event) { send(event.event, engine); },
                                        [&](const SetParam& set) { engine.setGameParam(set.id, set.value); }},
                       cues_[next_++].what);
        }
        // We run one cue per block, so the engine has taken a change before the next event reads what waits.
        return next_ < cues_.size() ? std::max(cues_[next_].at, at + 1) : OfflineRender::kNoCue;
    }

    [[nodiscard]] const std::vector<TimelineEntry>& timeline() const { return timeline_; }

private:
    engine::Frames frameOf(core::Ticks ticks) const { return document_->tempo.ticksToFrames(ticks, sampleRate_); }

    // Playback lands on a part's start or runs on past a part's end, so the playhead tells where in the block it did.
    void note(const engine::Engine& engine, engine::Frames at) {
        const engine::Frames now = engine.position().frames;
        const model::Marker* part = partAt(*document_, engine.position().ticks);
        const model::Marker* last = timeline_.empty() ? nullptr : timeline_.back().part;
        if (!timeline_.empty() && last == part) {
            return;
        }
        engine::Frames landing = now;
        if (part != nullptr) {
            landing = frameOf(part->at);
        } else if (last != nullptr) {
            landing = frameOf(last->at + last->length);
        }
        const engine::Frames earliest = timeline_.empty() ? 0 : timeline_.back().at;
        timeline_.push_back({.at = std::clamp(at - (now - landing), earliest, at), .part = part});
    }

    void send(const std::string& event, engine::Engine& engine) {
        const model::Marker* playing = partAt(*document_, engine.position().ticks);
        const model::EventMove eventMove =
            model::moveForEvent(document_->markers, event, playing, !engine.pendingPartChange());
        if (const model::PartMove* move = eventMove.moves()) {
            engine.changePart(partChange(*document_, *move));
        }
    }

    const model::Document* document_;
    double sampleRate_;
    std::vector<Cue> cues_;
    std::size_t next_ = 0;
    std::vector<TimelineEntry> timeline_;
};

Json timelineJson(const std::vector<TimelineEntry>& timeline, double sampleRate) {
    return timeline | std::views::transform([&](const TimelineEntry& entry) {
               return Json{{"seconds", rounded(static_cast<double>(entry.at) / sampleRate, 0.001)},
                           {"part", entry.part == nullptr ? Json(nullptr) : Json(entry.part->id.value)}};
           }) |
           std::ranges::to<Json::array_t>();
}

std::string timelineText(const std::vector<TimelineEntry>& timeline, double sampleRate) {
    std::string text;
    for (const TimelineEntry& entry : timeline) {
        text += std::format("{}{} at {:.2f} s", text.empty() ? "" : ", ",
                            entry.part == nullptr ? "no part" : entry.part->name,
                            static_cast<double>(entry.at) / sampleRate);
    }
    return text;
}

// We accept marker because the marker menu passes the part under that key.
std::string startKey(const Json& params) { return params.contains("start") ? "start" : "marker"; }

Json simulate(ProjectController& controller, const Registry& registry, const Json& params) {
    const std::filesystem::path file = registry.checkedPath(param<std::string>(params, "path"), PathAccess::Write);
    const model::Document document = liveDocument(controller, audibleTracks(controller.project().document()));
    const auto startName = param<std::string>(params, startKey(params));
    const model::Marker& start = findPartByIdOrName(document, startName);
    const double seconds = optionalParam<double>(params, "seconds").value_or(kDefaultSeconds);
    if (seconds <= 0) {
        throw AppError("give seconds above 0");
    }
    registry.checkRenderSeconds(seconds);
    const double rate = controller.sampleRate();
    Playthrough playthrough(document, rate, cuesParam(params, document, rate));
    if (!file.parent_path().empty()) {
        std::filesystem::create_directories(file.parent_path());
    }
    {
        AudioWriter writer(file, 2, rate,
                           audioEncoding(file, optionalParam<std::string>(params, "format"),
                                         optionalParam<double>(params, "quality")));
        renderFromPart(
            controller, registry, document, start, std::llround(seconds * rate),
            [&playthrough](engine::Engine& engine, engine::Frames at) { return playthrough.cue(engine, at); },
            [&writer](const std::vector<std::vector<float>>& chunk) { writer.write(chunk); },
            optionalParam<std::uint64_t>(params, "seed"));
    }
    return {{"file", file.string()},
            {"seconds", seconds},
            {"timeline", timelineJson(playthrough.timeline(), rate)},
            {"message", std::format("Rendered {:.0f} s to {}: {}", seconds, file.filename().string(),
                                    timelineText(playthrough.timeline(), rate))}};
}

std::string_view severityName(model::PartIssueKind kind) {
    return core::severityName(model::partIssueKind(kind).severity);
}

bool aboveLow(const model::PartIssue& issue) {
    return model::partIssueKind(issue.kind).severity != core::IssueSeverity::low;
}

Json issueJson(const model::PartIssue& issue, const model::Document& document) {
    const model::Marker& part = *model::findMarker(document, issue.part);
    return {{"kind", model::partIssueKind(issue.kind).id},
            {"severity", severityName(issue.kind)},
            {"part", issue.part.value},
            {"message", issue.message},
            {"from", positionState(part.at, document.tempo)},
            {"to", positionState(part.at + part.length, document.tempo)}};
}

Json check(ProjectController& controller, const Registry& registry) {
    const model::Document document = liveDocument(controller, audibleTracks(controller.project().document()));
    std::vector<model::PartIssue> issues = model::partIssues(document);
    std::ranges::move(seamClicks(controller, registry, document), std::back_inserter(issues));
    const auto toFix = std::ranges::count_if(issues, aboveLow);
    return {{"ok", toFix == 0},
            {"message",
             std::format("{} issues in the dynamic song, {} of them above low severity", std::ssize(issues), toFix)},
            {"issues", issues | std::views::transform([&](const model::PartIssue& issue) {
                           return issueJson(issue, document);
                       }) | std::ranges::to<Json::array_t>()}};
}

std::string checkDescription() {
    const std::string severities =
        core::join(model::kPartIssueKinds | std::views::transform([](const model::PartIssueKindName& kind) {
                       return std::format("{} {}", kind.id, severityName(kind.kind));
                   }),
                   ", ");
    return "List the issues of the dynamic song, each with its kind, severity, part, message and the part's range, and "
           "ok when every issue is low. length: a part that is not whole bars long. unreachable: a part no trigger "
           "reaches from the first part, where a trigger without from leaves every part, a via part counts as reached, "
           "a part that plays once runs on into the part at its end and a follow action with a chance reaches its "
           "part. deadEnd: a loop no trigger or follow action leaves while other parts exist. viaNotFill: a via part "
           "that is not a fill. click: the render of a seam, each loop's own wrap and each trigger's or follow "
           "action's jump from its source part's end, steps from one sample to the next far above the steps around "
           "it. Severities: " +
           severities + ".";
}

}  // namespace

void registerDynamicActions(Registry& registry, ProjectController& controller) {
    const Json partSchema{{"type", "string"}, {"description", "a part's marker id or name"}};
    registry.addAction(
        {.id = "dynamic.simulate",
         .title = "Simulate dynamic song",
         .description =
             "Render one playthrough of the dynamic song to path, offline and faster than realtime. It starts the part "
             "start and sends each of events, {at, event} with at in seconds of the output or as bar.beat.tick of "
             "output time, as part.event does once the output reaches it, so each change waits for its timing and "
             "plays its via part as it does live. Each of paramChanges, {at, param, value}, sets a game parameter at "
             "its time as dynamic.setParam does, so a list of them sweeps a parameter; game parameters start at their "
             "defaults. A part with follow actions plays one of them at its end, drawn with the seed, so the same seed "
             "gives the same playthrough. seconds (default 30) sets the length, and format and quality work as in "
             "export.mix. timeline lists which part played from which second of the file, read from the playhead of "
             "the render.",
         .aliases = {"playthrough", "game session"},
         .keywords = {"parts", "events", "triggers", "render"},
         .category = "Parts",
         .appliesTo =
             [&controller](const Json& params) {
                 const auto id = optionalParam<std::string>(params, startKey(params)).value_or("");
                 return model::isPart(controller.project().document().markers, model::MarkerId{id});
             },
         .schema = {{"required", {"path"}},
                    {"properties",
                     {{"path", {{"type", "string"}}},
                      {"start", partSchema},
                      {"events", {{"type", "array"}}},
                      {"paramChanges", {{"type", "array"}}},
                      {"seconds", {{"type", "number"}, {"exclusiveMinimum", 0}}},
                      {"seed", {{"type", "integer"}, {"minimum", 0}}},
                      {"format",
                       {{"type", "string"},
                        {"enum", kAudioFormats | std::views::keys | std::ranges::to<std::vector<std::string>>()}}},
                      {"quality", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}}}}},
         .run = [&controller, &registry](const Json& params) { return simulate(controller, registry, params); },
         .menus = {kMarkerContextMenu},
         .dialog = FileDialog{.param = "path",
                              .mode = FileDialogMode::Save,
                              .nameFilter = "Audio files (*.wav *.flac *.ogg *.opus *.mp3)",
                              .suffix = "wav"},
         .display = ResultDisplay::dialog});
    registry.addAction({.id = "dynamic.check",
                        .title = "Check song",
                        .description = checkDescription(),
                        .aliases = {"check dynamic song", "validate parts"},
                        .keywords = {"parts", "triggers", "clicks", "issues"},
                        .category = "Parts",
                        .run = [&controller, &registry](const Json&) { return check(controller, registry); },
                        .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "dynamic.export",
         .title = "Export dynamic song",
         .description =
             "Write the dynamic song to folder for the runtime's headless player: manifest.json and a 24-bit FLAC for "
             "each part of each track that plays audio. Each file holds the track's signal up to and including its "
             "last plugin insert, instrument and MIDI rendered, from the part's start to its end and then on until "
             "every track stays silent for 2 seconds, so a reverb or delay rings out past a part jump or loop. The "
             "built-in inserts after that point, the fader, pan, sends, buses and the master stay live in the "
             "manifest with their params, and lanes on them keep their curves. Time lanes on the frozen inserts play "
             "into the audio. A game lane on a frozen insert, a plugin on a bus, overlapping parts or a song without "
             "parts fail the export with a message naming them, before it writes any file. The player releases notes "
             "at each part's end, so a note held from one part into the part it runs on into stops there, and a part "
             "change before a part's end fades its frozen audio out over a few milliseconds without a ring out.",
         .aliases = {"export game music", "freeze dynamic song"},
         .keywords = {"parts", "runtime", "game", "manifest", "flac"},
         .category = "Parts",
         .schema = {{"required", {"folder"}}, {"properties", {{"folder", {{"type", "string"}}}}}},
         .run = [&controller,
                 &registry](const Json& params) { return exportDynamicSong(controller, registry, params); },
         .dialog = FileDialog{.param = "folder", .mode = FileDialogMode::Folder},
         .display = ResultDisplay::dialog});
}

}  // namespace emerick::app
