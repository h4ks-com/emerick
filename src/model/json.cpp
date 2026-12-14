#include "emerick/model/json.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

#include "emerick/core/base64.hpp"
#include "emerick/core/lookup.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/model/automation.hpp"
#include "emerick/model/midi_notes.hpp"
#include "emerick/model/part.hpp"

namespace emerick::model {

// NOLINTBEGIN(modernize-use-constraints): the nlohmann macro expands to enable_if
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AudioRoute, deviceId, channels)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MidiEvent, at, bytes)
// NOLINTEND(modernize-use-constraints)

void to_json(nlohmann::json& json, const MidiRoute& route) {
    json = {{"portId", route.portId},
            {"channel", route.channel},
            {"thru", route.thru},
            {"sysex", route.sysex},
            {"sourceTrack", route.sourceTrack.value}};
}

void from_json(const nlohmann::json& json, MidiRoute& route) {
    route = {.portId = json.at("portId"),
             .channel = json.at("channel"),
             .thru = json.at("thru"),
             .sysex = json.at("sysex"),
             .sourceTrack = TrackId{json.value("sourceTrack", std::string{})}};
}

namespace {

nlohmann::json sendToJson(const Send& send) {
    return {{"bus", send.bus.value}, {"levelDb", send.levelDb}, {"pre", send.pre}, {"enabled", send.enabled}};
}

Send sendFromJson(const nlohmann::json& json) {
    return {TrackId{json.at("bus")}, json.at("levelDb"), json.at("pre"), json.at("enabled")};
}

nlohmann::json laneToJson(const AutomationLane& lane) {
    return {{"param", lane.param}, {"points", lane.points | std::views::transform([](const AutomationPoint& point) {
                                                  return nlohmann::json{
                                                      {"id", point.id.value},
                                                      {"tick", point.tick},
                                                      {"value", point.value},
                                                      {"curve", core::automationCurveId(point.curve)}};
                                              }) | std::ranges::to<nlohmann::json::array_t>()}};
}

AutomationPoint pointFromJson(const nlohmann::json& json) {
    const auto& id = json.at("curve").get_ref<const std::string&>();
    const auto curve = core::automationCurveFromId(id);
    if (!curve) {
        throw std::runtime_error("unknown automation curve: " + id);
    }
    return {AutomationPointId{json.at("id")}, json.at("tick"), json.at("value"), *curve};
}

AutomationLane laneFromJson(const nlohmann::json& json) {
    AutomationLane lane{json.at("param"),
                        json.at("points") | std::views::transform(pointFromJson) | std::ranges::to<std::vector>()};
    sortPoints(lane);
    return lane;
}

nlohmann::json paramLaneToJson(const ParamLane& lane) {
    return {{"gameParam", lane.gameParam.value},
            {"param", lane.param},
            {"points", lane.points | std::views::transform([](const ParamLanePoint& point) {
                           return nlohmann::json{{"id", point.id.value},
                                                 {"at", point.at},
                                                 {"value", point.value},
                                                 {"curve", core::automationCurveId(point.curve)}};
                       }) | std::ranges::to<nlohmann::json::array_t>()}};
}

ParamLanePoint paramLanePointFromJson(const nlohmann::json& json) {
    const auto& id = json.at("curve").get_ref<const std::string&>();
    const auto curve = core::automationCurveFromId(id);
    if (!curve) {
        throw std::runtime_error("unknown automation curve: " + id);
    }
    return {AutomationPointId{json.at("id")}, json.at("at"), json.at("value"), *curve};
}

ParamLane paramLaneFromJson(const nlohmann::json& json) {
    ParamLane lane{GameParamId{json.at("gameParam")}, json.at("param"),
                   json.at("points") | std::views::transform(paramLanePointFromJson) | std::ranges::to<std::vector>()};
    sortPoints(lane);
    return lane;
}

nlohmann::json gameParamToJson(const GameParam& param) {
    return {{"id", param.id.value},
            {"name", param.name},
            {"min", param.min},
            {"max", param.max},
            {"default", param.defaultValue}};
}

GameParam gameParamFromJson(const nlohmann::json& json) {
    return {GameParamId{json.at("id")}, json.at("name"), json.at("min"), json.at("max"), json.at("default")};
}

AutomationMode automationModeFromJson(const nlohmann::json& json) {
    const std::string id = json.value("automationMode", std::string{automationModeId(AutomationMode::read)});
    const auto mode = automationModeFromId(id);
    if (!mode) {
        throw std::runtime_error("unknown automation mode: " + id);
    }
    return *mode;
}

nlohmann::json slotToJson(const std::optional<PluginSlot>& slot) {
    if (!slot) {
        return nullptr;
    }
    nlohmann::json json{{"pluginId", slot->pluginId},
                        {"bundle", slot->bundle},
                        {"name", slot->name},
                        {"format", core::pluginFormatName(slot->format).id},
                        {"state", core::toBase64(slot->state)}};
    if (!slot->vendor.empty()) {
        json["vendor"] = slot->vendor;
    }
    return json;
}

std::optional<PluginSlot> slotFromJson(const nlohmann::json& json) {
    if (json.is_null()) {
        return std::nullopt;
    }
    const auto& encoded = json.at("state").get_ref<const std::string&>();
    auto state = core::fromBase64(encoded);
    if (!state) {
        throw std::runtime_error("plugin state is not base64");
    }
    const std::string formatId = json.value("format", std::string{core::pluginFormatName(core::PluginFormat::clap).id});
    const auto format = core::pluginFormatFromId(formatId);
    if (!format) {
        throw std::runtime_error("unknown plugin format: " + formatId);
    }
    return PluginSlot{json.at("pluginId"), json.at("bundle"), json.at("name"),
                      *std::move(state),   *format,           json.value("vendor", "")};
}

}  // namespace

nlohmann::json insertToJson(const Insert& insert) {
    return {{"id", insert.id.value},
            {"type", insert.type},
            {"bypass", insert.bypass},
            {"params", insert.params},
            {"plugin", slotToJson(insert.plugin)}};
}

Insert insertFromJson(const nlohmann::json& json) {
    return {InsertId{json.at("id")}, json.at("type"), json.at("bypass"), json.at("params"),
            slotFromJson(json.value("plugin", nlohmann::json{}))};
}

namespace {

core::FadeShape fadeShapeFromJson(const nlohmann::json& json, const char* key) {
    const std::string id = json.value(key, std::string{core::fadeShapeId(core::FadeShape::linear)});
    const auto shape = core::fadeShapeFromId(id);
    if (!shape) {
        throw std::runtime_error("unknown fade shape: " + id);
    }
    return *shape;
}

std::vector<WarpMarker> warpFromJson(const nlohmann::json& json) {
    const auto warp = json.find("warp");
    if (warp == json.end()) {
        return {};
    }
    return *warp | std::views::transform([](const nlohmann::json& marker) {
        return WarpMarker{marker.at("srcSec"), marker.at("tick")};
    }) | std::ranges::to<std::vector>();
}

StretchMode stretchModeFromJson(const nlohmann::json& json) {
    const std::string id = json.value("stretchMode", std::string{stretchModeId(StretchMode::automatic)});
    const auto mode = stretchModeFromId(id);
    if (!mode) {
        throw std::runtime_error("unknown stretch mode: " + id);
    }
    return *mode;
}

// A clip that plays its file as it is writes no warp fields, so it saves as projects before warping did.
void addWarp(nlohmann::json& json, const AudioClip& audio) {
    if (!audio.warp.empty()) {
        json["warp"] = audio.warp | std::views::transform([](const WarpMarker& marker) {
                           return nlohmann::json{{"srcSec", marker.srcSec}, {"tick", marker.tick}};
                       }) |
                       std::ranges::to<nlohmann::json::array_t>();
    }
    if (audio.stretchMode != StretchMode::automatic) {
        json["stretchMode"] = stretchModeId(audio.stretchMode);
    }
}

nlohmann::json noteToJson(const Note& note) {
    nlohmann::json json{{"id", note.id.value}, {"pitch", note.pitch},   {"velocity", note.velocity},
                        {"start", note.start}, {"length", note.length}, {"channel", note.channel}};
    if (!note.lyric.empty()) {
        json["lyric"] = note.lyric;
    }
    return json;
}

Note noteFromJson(const nlohmann::json& json) {
    return {NoteId{json.at("id")}, json.at("pitch"),   json.at("velocity"),    json.at("start"),
            json.at("length"),     json.at("channel"), json.value("lyric", "")};
}

// Projects before format 4 keep their notes as note-ons and note-offs among the events.
MidiClip midiClipFromJson(const nlohmann::json& json) {
    MidiClip clip{ClipId{json.at("id")},
                  json.at("start"),
                  json.at("length"),
                  json.at("events"),
                  {},
                  json.value("muted", false),
                  json.value("loopLength", Ticks{0}),
                  json.value("name", std::string{}),
                  json.value("data", nlohmann::json{}),
                  TakeGroupId{json.value("takeGroup", std::string{})}};
    const auto notes = json.find("notes");
    if (notes == json.end()) {
        gatherNotes(clip);
    } else {
        clip.notes = *notes | std::views::transform(noteFromJson) | std::ranges::to<std::vector>();
    }
    return clip;
}

struct ClipType {
    std::string_view name;
    Clip (*fromJson)(const nlohmann::json& json);
};

// We index the table by the clip variant's index, so its rows follow the order of Clip's alternatives.
constexpr std::array kClipTypes{
    ClipType{"audio",
             [](const nlohmann::json& json) -> Clip {
                 return AudioClip{ClipId{json.at("id")},
                                  json.at("start"),
                                  json.at("length"),
                                  json.at("sourceOffset"),
                                  json.at("file"),
                                  json.at("gainDb"),
                                  json.at("fadeIn"),
                                  json.at("fadeOut"),
                                  fadeShapeFromJson(json, "fadeInShape"),
                                  fadeShapeFromJson(json, "fadeOutShape"),
                                  json.value("fadeInCurve", 0.0),
                                  json.value("fadeOutCurve", 0.0),
                                  json.value("muted", false),
                                  json.value("name", std::string{}),
                                  TakeGroupId{json.value("takeGroup", std::string{})},
                                  warpFromJson(json),
                                  stretchModeFromJson(json)};
             }},
    ClipType{"midi", [](const nlohmann::json& json) -> Clip { return midiClipFromJson(json); }},
};
static_assert(kClipTypes.size() == std::variant_size_v<Clip>);

nlohmann::json clipToJson(const Clip& clip) {
    nlohmann::json json = std::visit(
        core::Overloaded{[](const AudioClip& audio) -> nlohmann::json {
                             nlohmann::json written{{"id", audio.id.value},
                                                    {"start", audio.start},
                                                    {"length", audio.length},
                                                    {"sourceOffset", audio.sourceOffset},
                                                    {"file", audio.file},
                                                    {"gainDb", audio.gainDb},
                                                    {"fadeIn", audio.fadeIn},
                                                    {"fadeOut", audio.fadeOut},
                                                    {"fadeInShape", core::fadeShapeId(audio.fadeInShape)},
                                                    {"fadeOutShape", core::fadeShapeId(audio.fadeOutShape)},
                                                    {"fadeInCurve", audio.fadeInCurve},
                                                    {"fadeOutCurve", audio.fadeOutCurve},
                                                    {"muted", audio.muted}};
                             addWarp(written, audio);
                             return written;
                         },
                         [](const MidiClip& midi) -> nlohmann::json {
                             nlohmann::json written{{"id", midi.id.value},
                                                    {"start", midi.start},
                                                    {"length", midi.length},
                                                    {"events", midi.events},
                                                    {"notes", midi.notes | std::views::transform(noteToJson) |
                                                                  std::ranges::to<nlohmann::json::array_t>()},
                                                    {"muted", midi.muted},
                                                    {"loopLength", midi.loopLength}};
                             if (!midi.data.is_null()) {
                                 written["data"] = midi.data;
                             }
                             return written;
                         }},
        clip);
    json["type"] = kClipTypes.at(clip.index()).name;
    if (!clipName(clip).empty()) {
        json["name"] = clipName(clip);
    }
    if (!clipTakeGroup(clip).empty()) {
        json["takeGroup"] = clipTakeGroup(clip).value;
    }
    return json;
}

Clip clipFromJson(const nlohmann::json& json) {
    const auto& type = json.at("type").get_ref<const std::string&>();
    const auto* const found = core::findEntry(kClipTypes, type, &ClipType::name);
    if (found == nullptr) {
        throw std::runtime_error("unknown clip type: " + type);
    }
    return found->fromJson(json);
}

nlohmann::json trackToJson(const Track& track) {
    nlohmann::json clips = nlohmann::json::array();
    for (const Clip& clip : track.clips) {
        clips.push_back(clipToJson(clip));
    }
    nlohmann::json written{
        {"id", track.id.value},
        {"name", track.name},
        {"kind", track.kind},
        {"icon", track.icon},
        {"color", track.color},
        {"mute", track.mute},
        {"solo", track.solo},
        {"armed", track.armed},
        {"monitor", track.monitor},
        {"gainDb", track.gainDb},
        {"trimDb", track.trimDb},
        {"pan", track.pan},
        {"audioIn", track.audioIn},
        {"audioOut", track.audioOut},
        {"midiIn", track.midiIn},
        {"midiOut", track.midiOut},
        {"outputBus", track.outputBus.value},
        {"sends", track.sends | std::views::transform(sendToJson) | std::ranges::to<nlohmann::json::array_t>()},
        {"inserts", track.inserts | std::views::transform(insertToJson) | std::ranges::to<nlohmann::json::array_t>()},
        {"clips", std::move(clips)},
        {"automationMode", automationModeId(track.automationMode)},
        {"automation",
         track.automation | std::views::transform(laneToJson) | std::ranges::to<nlohmann::json::array_t>()},
        {"recordDelayMs", track.recordDelayMs},
        {"data", track.data},
        {"instrument", slotToJson(track.instrument)},
        {"preset", track.preset},
        {"paramLanes",
         track.paramLanes | std::views::transform(paramLaneToJson) | std::ranges::to<nlohmann::json::array_t>()}};
    if (track.stretchMode != StretchMode::automatic) {
        written["stretchMode"] = stretchModeId(track.stretchMode);
    }
    return written;
}

// Format 10 saved a MIDI track with an instrument as its own instrument kind.
std::string kindFromJson(const nlohmann::json& json) {
    const std::string kind = json.at("kind");
    return kind == "instrument" ? "midi" : kind;
}

Track trackFromJson(const nlohmann::json& json) {
    Track track{TrackId{json.at("id")},
                json.at("name"),
                kindFromJson(json),
                json.at("icon"),
                json.at("color"),
                json.at("mute"),
                json.at("solo"),
                json.at("armed"),
                json.at("monitor"),
                json.value("gainDb", 0.0),
                json.value("trimDb", 0.0),
                json.value("pan", 0.0),
                json.at("audioIn"),
                json.at("audioOut"),
                json.at("midiIn"),
                json.at("midiOut"),
                TrackId{json.value("outputBus", std::string{})},
                json.value("sends", nlohmann::json::array()) | std::views::transform(sendFromJson) |
                    std::ranges::to<std::vector>(),
                json.value("inserts", nlohmann::json::array()) | std::views::transform(insertFromJson) |
                    std::ranges::to<std::vector>(),
                {},
                automationModeFromJson(json),
                json.value("automation", nlohmann::json::array()) | std::views::transform(laneFromJson) |
                    std::ranges::to<std::vector>(),
                json.value("recordDelayMs", 0.0),
                json.at("data"),
                slotFromJson(json.value("instrument", nlohmann::json{})),
                json.value("preset", std::string{}),
                json.value("paramLanes", nlohmann::json::array()) | std::views::transform(paramLaneFromJson) |
                    std::ranges::to<std::vector>(),
                stretchModeFromJson(json)};
    for (const auto& clip : json.at("clips")) {
        track.clips.push_back(clipFromJson(clip));
    }
    return track;
}

nlohmann::json optionalIdJson(const std::optional<MarkerId>& id) {
    return id ? nlohmann::json(id->value) : nlohmann::json(nullptr);
}

std::optional<MarkerId> optionalIdFromJson(const nlohmann::json& json, const char* key) {
    const auto found = json.find(key);
    return found == json.end() || found->is_null() ? std::nullopt : std::optional{MarkerId{found->get<std::string>()}};
}

PartTrigger triggerFromJson(const nlohmann::json& json) {
    const std::string when = json.value("when", std::string{"bar"});
    const auto sync = partSyncFromId(when);
    if (!sync) {
        throw std::runtime_error("unknown part trigger timing: " + when);
    }
    return {.event = json.at("event"),
            .from = optionalIdFromJson(json, "from"),
            .when = *sync,
            .via = optionalIdFromJson(json, "via")};
}

PartFollow followFromJson(const nlohmann::json& json) {
    return {.to = MarkerId{json.at("to")},
            .chance = json.value("chance", std::uint32_t{1}),
            .via = optionalIdFromJson(json, "via")};
}

nlohmann::json markerToJson(const Marker& marker) {
    return {{"id", marker.id.value},
            {"name", marker.name},
            {"at", marker.at},
            {"color", marker.color ? nlohmann::json(*marker.color) : nlohmann::json(nullptr)},
            {"length", marker.length},
            {"role", partRoleId(marker.role)},
            {"triggers", toJson(marker.triggers)},
            {"follows", toJson(marker.follows)}};
}

PartRole partRoleFromJson(const nlohmann::json& json) {
    const std::string id = json.value("role", std::string{});
    if (id.empty()) {
        return PartRole::none;
    }
    const auto role = partRoleFromId(id);
    if (!role) {
        throw std::runtime_error("unknown part role: " + id);
    }
    return *role;
}

Marker markerFromJson(const nlohmann::json& json) {
    const auto& color = json.at("color");
    Marker marker{.id = MarkerId{json.at("id")},
                  .name = json.at("name"),
                  .at = json.at("at"),
                  .color = color.is_null() ? std::nullopt : std::optional<int>{color.get<int>()},
                  .role = partRoleFromJson(json),
                  .triggers = json.value("triggers", nlohmann::json::array()) | std::views::transform(triggerFromJson) |
                              std::ranges::to<std::vector>(),
                  .follows = json.value("follows", nlohmann::json::array()) | std::views::transform(followFromJson) |
                             std::ranges::to<std::vector>()};
    setPartLength(marker, json.value("length", Ticks{0}));
    return marker;
}

Cycle cycleFromJson(const nlohmann::json& json) {
    return {.enabled = json.value("enabled", false),
            .start = json.value("start", Ticks{0}),
            .end = json.value("end", Ticks{0})};
}

}  // namespace

nlohmann::json toJson(const PartTrigger& trigger) {
    return {{"event", trigger.event},
            {"from", optionalIdJson(trigger.from)},
            {"when", partSyncId(trigger.when)},
            {"via", optionalIdJson(trigger.via)}};
}

nlohmann::json toJson(const std::vector<PartTrigger>& triggers) {
    return triggers | std::views::transform([](const PartTrigger& trigger) { return toJson(trigger); }) |
           std::ranges::to<nlohmann::json::array_t>();
}

nlohmann::json toJson(const PartFollow& follow) {
    return {{"to", follow.to.value}, {"chance", follow.chance}, {"via", optionalIdJson(follow.via)}};
}

nlohmann::json toJson(const std::vector<PartFollow>& follows) {
    return follows | std::views::transform([](const PartFollow& follow) { return toJson(follow); }) |
           std::ranges::to<nlohmann::json::array_t>();
}

nlohmann::json toJson(const Document& document) {
    nlohmann::json tracks = nlohmann::json::array();
    for (const Track& track : document.tracks) {
        tracks.push_back(trackToJson(track));
    }
    nlohmann::json json{
        {"format", kFormatVersion},
        {"tempo",
         {{"bpm", document.tempo.bpm},
          {"numerator", document.tempo.meter.numerator},
          {"denominator", document.tempo.meter.denominator}}},
        {"tracks", std::move(tracks)},
        {"markers",
         document.markers | std::views::transform(markerToJson) | std::ranges::to<nlohmann::json::array_t>()},
        {"clockPorts", document.clockPorts},
        {"pluginData", document.pluginData},
        {"cycle", {{"enabled", document.cycle.enabled}, {"start", document.cycle.start}, {"end", document.cycle.end}}},
        {"selfContained", document.selfContained},
        {"view", document.view},
        {"masterGainDb", document.masterGainDb},
        {"gameParams",
         document.gameParams | std::views::transform(gameParamToJson) | std::ranges::to<nlohmann::json::array_t>()}};
    if (!document.master.inserts.empty()) {
        json["master"] = {{"inserts", document.master.inserts | std::views::transform(insertToJson) |
                                          std::ranges::to<nlohmann::json::array_t>()}};
    }
    return json;
}

Document documentFromJson(const nlohmann::json& json) {
    const auto& format = json.at("format");
    if (!format.is_number_integer() || format.get<int>() < 1 || format.get<int>() > kFormatVersion) {
        throw std::runtime_error("unsupported project format: " + format.dump());
    }
    const auto& tempo = json.at("tempo");
    Document document{{tempo.at("bpm"), {tempo.at("numerator"), tempo.at("denominator")}},
                      {},
                      json.value("markers", nlohmann::json::array()) | std::views::transform(markerFromJson) |
                          std::ranges::to<std::vector>(),
                      json.value("clockPorts", std::vector<std::string>{}),
                      json.value("pluginData", nlohmann::json::object()),
                      cycleFromJson(json.value("cycle", nlohmann::json::object())),
                      json.value("selfContained", false),
                      json.value("view", nlohmann::json::object()),
                      json.value("masterGainDb", 0.0),
                      json.value("gameParams", nlohmann::json::array()) | std::views::transform(gameParamFromJson) |
                          std::ranges::to<std::vector>()};
    keepTriggersOnParts(document.markers);
    document.master.inserts = json.value("master", nlohmann::json::object()).value("inserts", nlohmann::json::array()) |
                              std::views::transform(insertFromJson) | std::ranges::to<std::vector>();
    for (const auto& track : json.at("tracks")) {
        document.tracks.push_back(trackFromJson(track));
    }
    return document;
}

void writeJsonFile(const nlohmann::json& json, const std::filesystem::path& path) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::ofstream out(temporary);
    out << json.dump(2) << '\n';
    out.close();
    if (!out) {
        std::filesystem::remove(temporary);
        throw std::runtime_error("cannot write " + path.string());
    }
    std::filesystem::rename(temporary, path);
}

void saveProject(const Document& document, const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder / "audio");
    writeJsonFile(toJson(document), folder / "project.json");
}

Document loadProject(const std::filesystem::path& folder) {
    std::ifstream in(folder / "project.json");
    if (!in) {
        throw std::runtime_error("cannot read " + (folder / "project.json").string());
    }
    return documentFromJson(nlohmann::json::parse(in));
}

}  // namespace emerick::model
