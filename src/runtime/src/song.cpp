#include "emerick/engine/song.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <nlohmann/json.hpp>
#include <ranges>
#include <set>
#include <stdexcept>
#include <utility>

#include "emerick/core/part_trigger.hpp"

namespace emerick::engine {

namespace {

using Json = nlohmann::json;

constexpr std::array kPanLaws{std::pair{PanLaw::compensated, "compensated"}, std::pair{PanLaw::zeroDb, "zeroDb"},
                              std::pair{PanLaw::constantPower, "constantPower"},
                              std::pair{PanLaw::compromise, "compromise"}, std::pair{PanLaw::linear, "linear"}};
constexpr std::array kTargets{std::pair{AutomationTarget::gain, "gain"}, std::pair{AutomationTarget::pan, "pan"},
                              std::pair{AutomationTarget::mute, "mute"}, std::pair{AutomationTarget::send, "send"},
                              std::pair{AutomationTarget::insert, "insert"}};

template <class Value, std::size_t Size>
std::string nameOf(const std::array<std::pair<Value, const char*>, Size>& names, Value value) {
    return std::ranges::find(names, value, &std::pair<Value, const char*>::first)->second;
}

template <class Value, std::size_t Size>
Value valueOf(const std::array<std::pair<Value, const char*>, Size>& names, const std::string& name,
              std::string_view what) {
    const auto found = std::ranges::find(names, name, [](const auto& entry) { return std::string(entry.second); });
    if (found == names.end()) {
        throw std::invalid_argument("the manifest names an unknown " + std::string(what) + " " + name);
    }
    return found->first;
}

std::string syncName(PartSync sync) {
    return std::string(std::ranges::find(core::kPartSyncs, sync, &core::PartSyncName::sync)->id);
}

PartSync syncOf(const std::string& name) {
    // NOLINTNEXTLINE(readability-qualified-auto): the WebAssembly build wraps array iterators, which are not pointers.
    const auto found = std::ranges::find(core::kPartSyncs, name, &core::PartSyncName::id);
    if (found == core::kPartSyncs.end()) {
        throw std::invalid_argument("the manifest names an unknown part timing " + name);
    }
    return found->sync;
}

core::AutomationCurve curveOf(const std::string& name) {
    const auto curve = core::automationCurveFromId(name);
    if (!curve) {
        throw std::invalid_argument("the manifest names an unknown curve " + name);
    }
    return *curve;
}

Json optionalJson(const std::optional<std::string>& value) { return value ? Json(*value) : Json(nullptr); }

std::optional<std::string> optionalString(const Json& json, const char* key) {
    const auto found = json.find(key);
    return found == json.end() || found->is_null() ? std::nullopt : std::optional{found->get<std::string>()};
}

const Insert* findInsert(const Track& track, const std::string& id) {
    const auto found = std::ranges::find(track.inserts, id, &Insert::id);
    return found == track.inserts.end() ? nullptr : &*found;
}

const Insert& laneInsert(const Track& track, const std::string& id) {
    const Insert* insert = findInsert(track, id);
    if (insert == nullptr || insert->plugin) {
        throw std::invalid_argument("a lane on track " + track.id + " moves insert " + id +
                                    ", which the track does not play live");
    }
    return *insert;
}

std::string paramName(const Track& track, const std::string& insert, std::size_t param) {
    const EffectSpec& spec = effectSpec(laneInsert(track, insert).type);
    if (param >= spec.params.size()) {
        throw std::invalid_argument("a lane on track " + track.id + " moves a param insert " + insert + " lacks");
    }
    return std::string(spec.params[param].id);
}

std::size_t paramIndexOf(const Track& track, const std::string& insert, const std::string& name) {
    const EffectSpec& spec = effectSpec(laneInsert(track, insert).type);
    const auto index = paramIndex(spec, name);
    if (!index) {
        throw std::invalid_argument("insert " + insert + " on track " + track.id + " has no param " + name);
    }
    return *index;
}

// A lane on an insert names the param, and a lane on a send names the bus.
Json laneTarget(const Track& track, AutomationTarget target, const std::string& bus, const std::string& insert,
                std::size_t param) {
    Json json{{"target", nameOf(kTargets, target)}};
    if (target == AutomationTarget::send) {
        json["bus"] = bus;
    }
    if (target == AutomationTarget::insert) {
        json["insert"] = insert;
        json["param"] = paramName(track, insert, param);
    }
    return json;
}

template <class Lane>
void readLaneTarget(const Json& json, const Track& track, Lane& lane) {
    lane.target = valueOf(kTargets, json.at("target").get<std::string>(), "lane target");
    lane.bus = json.value("bus", "");
    if (lane.target == AutomationTarget::insert) {
        lane.insert = json.at("insert").get<std::string>();
        lane.param = paramIndexOf(track, lane.insert, json.at("param").get<std::string>());
    }
}

Json insertJson(const Insert& insert) {
    const EffectSpec& spec = effectSpec(insert.type);
    Json params = Json::object();
    for (std::size_t index = 0; index < spec.params.size(); ++index) {
        params[std::string(spec.params[index].id)] = insert.params[index];
    }
    return {{"id", insert.id}, {"effect", spec.id}, {"bypass", insert.bypass}, {"params", params}};
}

Insert parseInsert(const Json& json) {
    const auto effect = json.at("effect").get<std::string>();
    const EffectSpec* spec = findEffect(effect);
    if (spec == nullptr) {
        throw std::invalid_argument("the manifest names an unknown effect " + effect);
    }
    Insert insert{.id = json.at("id").get<std::string>(),
                  .type = spec->type,
                  .bypass = json.value("bypass", false),
                  .params = defaultParams(*spec),
                  .plugin = nullptr};
    const Json params = json.value("params", Json::object());
    for (const auto& [name, value] : params.items()) {
        const auto index = paramIndex(*spec, name);
        if (!index) {
            throw std::invalid_argument(std::format("effect {} has no param {}", effect, name));
        }
        insert.params[*index] = value.get<float>();
    }
    return insert;
}

Json clipJson(const AudioClip& clip) {
    return {{"file", clip.path.string()},
            {"start", clip.start},
            {"length", clip.length},
            {"gain", clip.gain},
            {"tail", clip.tail}};
}

AudioClip parseClip(const Json& json) {
    AudioClip clip;
    clip.path = json.at("file").get<std::string>();
    clip.start = json.at("start").get<Ticks>();
    clip.length = json.at("length").get<Ticks>();
    clip.gain = json.value("gain", 1.0F);
    clip.tail = json.value("tail", Frames{0});
    if (clip.length <= 0 || clip.tail < 0) {
        throw std::invalid_argument("clip " + clip.path.string() + " needs a length above 0 and a tail from 0 on");
    }
    return clip;
}

Json trackJson(const SongTrack& song) {
    const Track& track = song.track;
    Json lanes = Json::array();
    for (const AutomationLane& lane : track.automation) {
        Json json = laneTarget(track, lane.target, lane.bus, lane.insert, lane.param);
        json["points"] =
            lane.points | std::views::transform([](const AutomationPoint& point) {
                return Json{
                    {"tick", point.tick}, {"value", point.value}, {"curve", core::automationCurveId(point.curve)}};
            }) |
            std::ranges::to<Json::array_t>();
        lanes.push_back(std::move(json));
    }
    Json gameLanes = Json::array();
    for (const GameLane& lane : track.gameLanes) {
        Json json = laneTarget(track, lane.target, lane.bus, lane.insert, lane.param);
        json["gameParam"] = lane.gameParam;
        json["points"] =
            lane.points | std::views::transform([](const GamePoint& point) {
                return Json{{"at", point.at}, {"value", point.value}, {"curve", core::automationCurveId(point.curve)}};
            }) |
            std::ranges::to<Json::array_t>();
        gameLanes.push_back(std::move(json));
    }
    return {{"id", track.id},
            {"name", song.name},
            {"kind", track.kind == TrackKind::bus ? "bus" : "audio"},
            {"toMaster", song.toMaster},
            {"outputBus", track.outputBus},
            {"gain", track.gain},
            {"pan", track.pan},
            {"mute", track.mute},
            {"solo", track.solo},
            {"sends", track.sends | std::views::transform([](const Send& send) {
                          return Json{{"bus", send.bus}, {"gain", send.gain}, {"pre", send.pre}};
                      }) | std::ranges::to<Json::array_t>()},
            {"inserts", track.inserts | std::views::transform(insertJson) | std::ranges::to<Json::array_t>()},
            {"clips", track.audioClips | std::views::transform(clipJson) | std::ranges::to<Json::array_t>()},
            {"lanes", lanes},
            {"gameLanes", gameLanes}};
}

SongTrack parseTrack(const Json& json) {
    SongTrack song{.name = json.value("name", ""), .toMaster = json.value("toMaster", false), .track = {}};
    Track& track = song.track;
    track.id = json.at("id").get<std::string>();
    const auto kind = json.value("kind", "audio");
    if (kind != "audio" && kind != "bus") {
        throw std::invalid_argument("track " + track.id + " has the unknown kind " + kind);
    }
    track.kind = kind == "bus" ? TrackKind::bus : TrackKind::audio;
    track.outputBus = json.value("outputBus", "");
    track.gain = json.value("gain", 1.0F);
    track.pan = json.value("pan", 0.0F);
    track.mute = json.value("mute", false);
    track.solo = json.value("solo", false);
    for (const Json& send : json.value("sends", Json::array())) {
        track.sends.push_back({.bus = send.at("bus").get<std::string>(),
                               .gain = send.value("gain", 1.0F),
                               .pre = send.value("pre", false)});
    }
    track.inserts =
        json.value("inserts", Json::array()) | std::views::transform(parseInsert) | std::ranges::to<std::vector>();
    track.audioClips =
        json.value("clips", Json::array()) | std::views::transform(parseClip) | std::ranges::to<std::vector>();
    for (const Json& entry : json.value("lanes", Json::array())) {
        AutomationLane lane;
        readLaneTarget(entry, track, lane);
        for (const Json& point : entry.at("points")) {
            lane.points.push_back({.tick = point.at("tick").get<Ticks>(),
                                   .value = point.at("value").get<float>(),
                                   .curve = curveOf(point.value("curve", "linear"))});
        }
        track.automation.push_back(std::move(lane));
    }
    for (const Json& entry : json.value("gameLanes", Json::array())) {
        GameLane lane;
        readLaneTarget(entry, track, lane);
        lane.gameParam = entry.at("gameParam").get<std::string>();
        for (const Json& point : entry.at("points")) {
            lane.points.push_back({.at = point.at("at").get<double>(),
                                   .value = point.at("value").get<float>(),
                                   .curve = curveOf(point.value("curve", "linear"))});
        }
        track.gameLanes.push_back(std::move(lane));
    }
    return song;
}

Json partJson(const SongPart& part, const core::TempoMap& tempo) {
    return {{"id", part.id},
            {"name", part.name},
            {"role", part.role},
            {"start", part.range.start},
            {"end", part.range.end},
            {"loops", part.loops},
            {"bpm", tempo.bpm},
            {"meter", {tempo.meter.numerator, tempo.meter.denominator}},
            {"triggers", part.triggers | std::views::transform([](const SongTrigger& trigger) {
                             return Json{{"event", trigger.event},
                                         {"from", optionalJson(trigger.from)},
                                         {"when", syncName(trigger.when)},
                                         {"via", optionalJson(trigger.via)}};
                         }) | std::ranges::to<Json::array_t>()},
            {"follows", part.follows | std::views::transform([](const SongFollow& follow) {
                            return Json{
                                {"to", follow.to}, {"chance", follow.chance}, {"via", optionalJson(follow.via)}};
                        }) | std::ranges::to<Json::array_t>()}};
}

SongPart parsePart(const Json& json) {
    SongPart part{.id = json.at("id").get<std::string>(),
                  .name = json.value("name", ""),
                  .role = json.value("role", ""),
                  .range = {.start = json.at("start").get<Ticks>(), .end = json.at("end").get<Ticks>()},
                  .loops = json.value("loops", true),
                  .triggers = {},
                  .follows = {}};
    if (part.range.end <= part.range.start || part.range.start < 0) {
        throw std::invalid_argument("part " + part.id + " needs a start from 0 on and an end after it");
    }
    for (const Json& trigger : json.value("triggers", Json::array())) {
        part.triggers.push_back({.event = trigger.at("event").get<std::string>(),
                                 .from = optionalString(trigger, "from"),
                                 .when = syncOf(trigger.value("when", "bar")),
                                 .via = optionalString(trigger, "via")});
    }
    for (const Json& follow : json.value("follows", Json::array())) {
        part.follows.push_back({.to = follow.at("to").get<std::string>(),
                                .chance = follow.value("chance", std::uint32_t{1}),
                                .via = optionalString(follow, "via")});
    }
    return part;
}

core::TempoMap partTempo(const Json& json) {
    const auto meter = json.at("meter").get<std::array<int, 2>>();
    return {.bpm = json.at("bpm").get<double>(), .meter = {.numerator = meter[0], .denominator = meter[1]}};
}

void checkSong(const Song& song) {
    if (song.parts.empty()) {
        throw std::invalid_argument("the manifest has no parts");
    }
    if (song.sampleRate <= 0 || song.tempo.bpm <= 0 || song.tempo.meter.numerator <= 0) {
        throw std::invalid_argument("the manifest needs a sample rate, tempo and meter above 0");
    }
    if (const int denominator = song.tempo.meter.denominator;
        denominator <= 0 || denominator > 32 || !std::has_single_bit(static_cast<unsigned>(denominator))) {
        throw std::invalid_argument("the manifest needs a meter denominator of 1, 2, 4, 8, 16 or 32");
    }
    for (const SongParam& param : song.params) {
        if (!(param.minimum <= param.maximum)) {
            throw std::invalid_argument("game parameter " + param.id + " needs a minimum at or below its maximum");
        }
    }
    const auto checkPart = [&](const std::string& id, const std::string& by) {
        if (std::ranges::find(song.parts, id, &SongPart::id) == song.parts.end()) {
            throw std::invalid_argument(by + " names the unknown part " + id);
        }
    };
    for (const SongPart& part : song.parts) {
        for (const SongTrigger& trigger : part.triggers) {
            for (const auto& id : {trigger.from, trigger.via}) {
                if (id) {
                    checkPart(*id, "a trigger of part " + part.id);
                }
            }
        }
        for (const SongFollow& follow : part.follows) {
            checkPart(follow.to, "a follow action of part " + part.id);
            if (follow.via) {
                checkPart(*follow.via, "a follow action of part " + part.id);
            }
        }
    }
}

const SongPart& partOf(const Song& song, const std::string& id) {
    return *std::ranges::find(song.parts, id, &SongPart::id);
}

std::optional<TimeRange> optionalRange(const Song& song, const std::optional<std::string>& id) {
    return id ? std::optional{partOf(song, *id).range} : std::nullopt;
}

}  // namespace

std::string songJson(const Song& song) {
    Json json{{"format", kSongFormat},
              {"sampleRate", song.sampleRate},
              {"masterGain", song.masterGain},
              {"panLaw", nameOf(kPanLaws, song.panLaw)},
              {"parts", song.parts | std::views::transform([&](const SongPart& part) {
                            return partJson(part, song.tempo);
                        }) | std::ranges::to<Json::array_t>()},
              {"gameParams", song.params | std::views::transform([](const SongParam& param) {
                                 return Json{{"id", param.id},
                                             {"name", param.name},
                                             {"minimum", param.minimum},
                                             {"maximum", param.maximum},
                                             {"default", param.defaultValue}};
                             }) | std::ranges::to<Json::array_t>()},
              {"tracks", song.tracks | std::views::transform(trackJson) | std::ranges::to<Json::array_t>()},
              {"audio", songAudioFiles(song)}};
    if (!song.masterInserts.empty()) {
        json["masterInserts"] =
            Json(song.masterInserts | std::views::transform(insertJson) | std::ranges::to<Json::array_t>());
    }
    return json.dump(2);
}

Song parseSong(std::string_view text) {
    const Json json = Json::parse(text);
    if (const int format = json.at("format").get<int>(); format != kSongFormat) {
        throw std::invalid_argument("the manifest has format " + std::to_string(format) + " and this player reads " +
                                    std::to_string(kSongFormat));
    }
    Song song;
    song.sampleRate = json.at("sampleRate").get<double>();
    song.masterGain = json.value("masterGain", 1.0F);
    song.panLaw = valueOf(kPanLaws, json.value("panLaw", "compensated"), "pan law");
    const Json& parts = json.at("parts");
    if (parts.empty()) {
        throw std::invalid_argument("the manifest has no parts");
    }
    song.tempo = partTempo(parts.front());
    for (const Json& part : parts) {
        if (partTempo(part) != song.tempo) {
            throw std::invalid_argument("every part needs the tempo and meter of the first part");
        }
        song.parts.push_back(parsePart(part));
    }
    for (const Json& param : json.value("gameParams", Json::array())) {
        song.params.push_back({.id = param.at("id").get<std::string>(),
                               .name = param.value("name", ""),
                               .minimum = param.at("minimum").get<double>(),
                               .maximum = param.at("maximum").get<double>(),
                               .defaultValue = param.at("default").get<double>()});
    }
    song.tracks =
        json.value("tracks", Json::array()) | std::views::transform(parseTrack) | std::ranges::to<std::vector>();
    song.masterInserts = json.value("masterInserts", Json::array()) | std::views::transform(parseInsert) |
                         std::ranges::to<std::vector>();
    checkSong(song);
    return song;
}

std::vector<std::string> songAudioFiles(const Song& song) {
    std::set<std::string> files;
    for (const SongTrack& track : song.tracks) {
        for (const AudioClip& clip : track.track.audioClips) {
            files.insert(clip.path.string());
        }
    }
    return {files.begin(), files.end()};
}

Session songSession(const Song& song, const std::string& device) {
    Session session;
    session.tempo = song.tempo;
    session.panLaw = song.panLaw;
    session.masterGain = song.masterGain;
    session.masterInserts = song.masterInserts;
    for (const SongTrack& entry : song.tracks) {
        Track track = entry.track;
        track.audioOut = entry.toMaster ? AudioRoute{device, {1, 2}} : AudioRoute{};
        session.tracks.push_back(std::move(track));
    }
    for (const SongPart& part : song.parts) {
        session.parts.push_back({.range = part.range,
                                 .follows = part.follows | std::views::transform([&](const SongFollow& follow) {
                                                const SongPart& to = partOf(song, follow.to);
                                                return FollowAction{.to = to.range,
                                                                    .loops = to.loops,
                                                                    .via = optionalRange(song, follow.via),
                                                                    .chance = follow.chance};
                                            }) |
                                            std::ranges::to<std::vector>()});
    }
    session.gameParams = song.params | std::views::transform([](const SongParam& param) {
                             return GameValue{.id = param.id, .value = static_cast<float>(param.defaultValue)};
                         }) |
                         std::ranges::to<std::vector>();
    return session;
}

const SongPart* findSongPart(const Song& song, std::string_view idOrName) {
    const auto found = std::ranges::find_if(
        song.parts, [&](const SongPart& part) { return part.id == idOrName || part.name == idOrName; });
    return found == song.parts.end() ? nullptr : &*found;
}

const SongPart* songPartAt(const Song& song, Ticks tick) {
    const auto found = std::ranges::find_if(song.parts | std::views::reverse, [&](const SongPart& part) {
        return part.range.start <= tick && tick < part.range.end;
    });
    return found == std::ranges::rend(song.parts) ? nullptr : &*found;
}

const SongParam* findSongParam(const Song& song, std::string_view idOrName) {
    const auto found = std::ranges::find_if(
        song.params, [&](const SongParam& param) { return param.id == idOrName || param.name == idOrName; });
    return found == song.params.end() ? nullptr : &*found;
}

PartChange songPartChange(const SongPart& part, PartSync sync) {
    return {.part = part.range, .loops = part.loops, .via = std::nullopt, .sync = sync};
}

std::optional<PartChange> songEventChange(const Song& song, std::string_view event, const SongPart* playing,
                                          bool settled) {
    const auto match =
        core::triggerFor<SongPart>(song.parts, event, playing == nullptr ? std::nullopt : std::optional{playing->id});
    if (!match || (playing != nullptr && match->to->id == playing->id && settled)) {
        return std::nullopt;
    }
    return PartChange{.part = match->to->range,
                      .loops = match->to->loops,
                      .via = optionalRange(song, match->trigger->via),
                      .sync = match->trigger->when};
}

}  // namespace emerick::engine
