#include "emerick/app/dynamic_export.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/project_controller.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/stem_export.hpp"
#include "emerick/engine/song.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

namespace {

// A 24-bit file rounds anything below half its step to zero, so a tail ends at its last sample above that.
constexpr float kSilence = 1.0F / (1 << 24);
constexpr double kMaxTailSeconds = 30.0;
// A delay can fall silent between its echoes, so a tail ends only after this long without a sound.
constexpr double kQuietSeconds = 2.0;

bool builtIn(const model::Insert& insert) { return !insert.plugin && engine::findEffect(insert.type) != nullptr; }

// The inserts up to and including the track's last plugin, which the export renders into audio.
std::set<std::string> frozenInserts(const model::Track& track) {
    const auto last = std::ranges::find_if(track.inserts | std::views::reverse, std::not_fn(builtIn));
    const auto count = std::distance(last, track.inserts.rend());
    return track.inserts | std::views::take(count) |
           std::views::transform([](const model::Insert& insert) { return insert.id.value; }) |
           std::ranges::to<std::set>();
}

std::string insertTitle(const model::Insert& insert) { return insert.plugin ? insert.plugin->name : insert.type; }

bool movesInsert(const std::string& laneParam, const std::string& insert) {
    return laneParam.starts_with(insert + ".");
}

void checkExportable(const model::Document& document) {
    const std::vector<const model::Marker*> parts = model::parts(document);
    if (parts.empty()) {
        throw AppError("cannot export: add a part first");
    }
    for (const model::Marker* part : parts) {
        for (const model::Marker* other : parts) {
            if (part != other && part->at <= other->at && other->at < part->at + part->length) {
                throw AppError(
                    std::format("cannot export: parts {} and {} overlap; move them apart", part->name, other->name));
            }
        }
    }
    for (const model::Track& track : document.tracks) {
        if (track.kind == "bus") {
            if (const auto plugin = std::ranges::find_if(track.inserts, std::not_fn(builtIn));
                plugin != track.inserts.end()) {
                throw AppError(
                    std::format("cannot export: bus {} plays {}, and the export freezes only tracks; move "
                                "it onto the tracks that feed the bus",
                                track.name, insertTitle(*plugin)));
            }
            continue;
        }
        const std::set<std::string> frozen = frozenInserts(track);
        for (const model::Insert& insert : track.inserts) {
            if (!frozen.contains(insert.id.value)) {
                continue;
            }
            for (const model::ParamLane& lane : track.paramLanes) {
                if (movesInsert(lane.param, insert.id.value)) {
                    throw AppError(std::format(
                        "cannot export: the game lane {} on track {} moves {}, which the export freezes into audio; "
                        "move the lane to a built-in insert after the track's last plugin, or remove it",
                        lane.param, track.name, insertTitle(insert)));
                }
            }
        }
    }
}

// The document the freeze renders: every track keeps its inserts up to its last plugin.
model::Document freezeDocument(model::Document document) {
    for (model::Track& track : document.tracks) {
        const std::set<std::string> frozen = frozenInserts(track);
        std::erase_if(track.inserts, [&](const model::Insert& insert) { return !frozen.contains(insert.id.value); });
    }
    return document;
}

bool playsAudio(const engine::Track& track) {
    return track.kind != engine::TrackKind::bus &&
           (!track.audioOut.channels.empty() || !track.outputBus.empty() || !track.sends.empty());
}

struct Frozen {
    std::string trackId;
    float peak = 0.0F;
    engine::Frames lastSound = -1;
};

// Plays every exported track's chain up to its freeze point into its own pair of render channels.
engine::Session freezeSession(engine::Session session, const std::vector<Frozen>& frozen) {
    std::erase_if(session.tracks, [](const engine::Track& track) { return track.kind == engine::TrackKind::bus; });
    for (engine::Track& track : session.tracks) {
        const auto index = std::ranges::find(frozen, track.id, &Frozen::trackId) - frozen.begin();
        track.mute = false;
        track.solo = false;
        track.audioOut = {};
        track.outputBus.clear();
        track.sends.clear();
        track.captureOut = {};
        track.gameLanes.clear();
        std::erase_if(track.automation, [](const engine::AutomationLane& lane) {
            return lane.target != engine::AutomationTarget::insert;
        });
        if (std::cmp_less(index, frozen.size())) {
            const auto channel = static_cast<int>(2 * index) + 1;
            track.chainOut = {OfflineRender::kDevice, {channel, channel + 1}};
        }
    }
    session.masterGain = 1.0F;
    session.masterInserts.clear();
    session.cycle = {};
    session.parts.clear();
    return session;
}

struct PartAudio {
    SpilledAudio audio;
    engine::Frames frames = 0;
};

// Renders the part from its start, stops at its end and lets every track ring until all stay silent for kQuietSeconds.
PartAudio renderPart(ProjectController& controller, const Registry& registry, const model::Document& freeze,
                     const engine::Session& session, const model::Marker& part, std::vector<Frozen>& frozen) {
    const double rate = controller.sampleRate();
    const engine::Frames partFrames =
        freeze.tempo.ticksToFrames(part.at + part.length, rate) - freeze.tempo.ticksToFrames(part.at, rate);
    PartAudio result{.audio = SpilledAudio(std::max<std::size_t>(2 * frozen.size(), 2)), .frames = 0};
    for (Frozen& track : frozen) {
        track.peak = 0.0F;
        track.lastSound = -1;
    }
    OfflineRender render(session, registry, playbackContext(controller, freeze), rate, true, 0, part.at);
    render.setCue([partFrames, stopped = false](engine::Engine& engine, engine::Frames at) mutable {
        if (at < partFrames) {
            return partFrames;
        }
        if (!stopped) {
            engine.stop();
            stopped = true;
        }
        return OfflineRender::kNoCue;
    });
    const auto quiet = static_cast<engine::Frames>(std::llround(kQuietSeconds * rate));
    engine::Frames heard = 0;
    std::stop_source stop;
    const auto sink = [&](std::vector<std::vector<float>> chunk) {
        const auto length = static_cast<engine::Frames>(chunk.front().size());
        for (std::size_t index = 0; index < frozen.size(); ++index) {
            for (const std::size_t channel : {2 * index, (2 * index) + 1}) {
                for (engine::Frames frame = 0; frame < length; ++frame) {
                    const float level = std::abs(chunk[channel][static_cast<std::size_t>(frame)]);
                    frozen[index].peak = std::max(frozen[index].peak, level);
                    if (level >= kSilence * std::max(frozen[index].peak, 1.0F)) {
                        frozen[index].lastSound = std::max(frozen[index].lastSound, result.frames + frame);
                        heard = std::max(heard, result.frames + frame + 1);
                    }
                }
            }
        }
        result.audio.append(chunk);
        result.frames += length;
        if (result.frames >= std::max(heard, partFrames) + quiet) {
            stop.request_stop();
        }
    };
    render.process(
        partFrames + std::llround(kMaxTailSeconds * rate), sink, [&render] { render.idleInstruments(); },
        stop.get_token());
    result.frames = partFrames;
    return result;
}

// A power of two scales a float exactly, so a louder track keeps every bit in its file and its clip gain undoes it.
float scaleFor(float peak) { return peak > 1.0F ? std::exp2(std::ceil(std::log2(peak))) : 1.0F; }

std::string fileName(const std::string& trackId, const model::Marker& part) {
    return trackId + "-" + part.id.value + ".flac";
}

struct RenderedPart {
    PartAudio audio;
    // By frozen track, the clip of each track that sounds in the part.
    std::vector<std::optional<engine::AudioClip>> clips;
};

std::vector<std::optional<engine::AudioClip>> partClips(const PartAudio& part, const model::Marker& marker,
                                                        const std::vector<Frozen>& frozen) {
    std::vector<std::optional<engine::AudioClip>> clips(frozen.size());
    for (std::size_t index = 0; index < frozen.size(); ++index) {
        if (frozen[index].lastSound < 0) {
            continue;
        }
        engine::AudioClip& clip = clips[index].emplace();
        clip.path = fileName(frozen[index].trackId, marker);
        clip.start = marker.at;
        clip.length = marker.length;
        clip.gain = scaleFor(frozen[index].peak);
        clip.tail = std::max(frozen[index].lastSound + 1, part.frames) - part.frames;
    }
    return clips;
}

// Writes each sounding track of the part to its clip's file, divided by the clip's gain.
void writePart(const std::filesystem::path& folder, const RenderedPart& part, double rate) {
    std::vector<std::optional<AudioWriter>> writers(part.clips.size());
    for (std::size_t index = 0; index < part.clips.size(); ++index) {
        if (const std::optional<engine::AudioClip>& clip = part.clips[index]) {
            writers[index].emplace(folder / clip->path, 2, rate, AudioEncoding{.format = AudioFormat::Flac});
        }
    }
    engine::Frames done = 0;
    part.audio.audio.replay([&](std::span<const std::vector<float>> chunk) {
        const auto length = static_cast<engine::Frames>(chunk.front().size());
        for (std::size_t index = 0; index < part.clips.size(); ++index) {
            const std::optional<engine::AudioClip>& clip = part.clips[index];
            std::optional<AudioWriter>& writer = writers[index];
            if (!clip || !writer) {
                continue;
            }
            const engine::Frames take = std::clamp<engine::Frames>(part.audio.frames + clip->tail - done, 0, length);
            if (take == 0) {
                continue;
            }
            std::vector<std::vector<float>> pair;
            for (const std::size_t channel : {2 * index, (2 * index) + 1}) {
                pair.push_back(chunk[channel] | std::views::take(take) |
                               std::views::transform([&](float sample) { return sample / clip->gain; }) |
                               std::ranges::to<std::vector>());
            }
            writer->write(pair);
        }
        done += length;
    });
}

// We read the manifest back as the player will, so a song the player refuses fails the export before we write a file.
void checkPlayable(const engine::Song& song) {
    try {
        engine::parseSong(engine::songJson(song));
    } catch (const std::invalid_argument& failure) {
        throw AppError(std::format("cannot export: {}", failure.what()));
    }
}

engine::SongPart songPart(const model::Marker& part) {
    const auto partId = [&](const std::optional<model::MarkerId>& id) {
        return id ? std::optional{id->value} : std::nullopt;
    };
    return {.id = part.id.value,
            .name = part.name,
            .role = std::string(model::partRoleId(part.role)),
            .range = {.start = part.at, .end = part.at + part.length},
            .loops = part.role == model::PartRole::loop,
            .triggers = part.triggers | std::views::transform([&](const model::PartTrigger& trigger) {
                            return engine::SongTrigger{.event = trigger.event,
                                                       .from = partId(trigger.from),
                                                       .when = trigger.when,
                                                       .via = partId(trigger.via)};
                        }) |
                        std::ranges::to<std::vector>(),
            .follows = part.follows | std::views::transform([&](const model::PartFollow& follow) {
                           return engine::SongFollow{
                               .to = follow.to.value, .chance = follow.chance, .via = partId(follow.via)};
                       }) |
                       std::ranges::to<std::vector>()};
}

// The track as the song plays it: its frozen audio as clips, and what follows the freeze point live.
engine::SongTrack songTrack(const engine::Track& mixed, const model::Track& source,
                            std::vector<engine::AudioClip> clips) {
    const std::set<std::string> frozen = frozenInserts(source);
    engine::Track track;
    track.id = mixed.id;
    track.kind = mixed.kind == engine::TrackKind::bus ? engine::TrackKind::bus : engine::TrackKind::audio;
    track.mute = mixed.mute;
    track.solo = mixed.solo;
    track.gain = mixed.gain;
    track.pan = mixed.pan;
    track.outputBus = mixed.outputBus;
    track.sends = mixed.sends;
    track.inserts = mixed.inserts;
    track.audioClips = std::move(clips);
    track.automation = mixed.automation;
    track.gameLanes = mixed.gameLanes;
    std::erase_if(track.inserts, [&](const engine::Insert& insert) { return frozen.contains(insert.id); });
    std::erase_if(track.automation, [&](const engine::AutomationLane& lane) {
        return lane.target == engine::AutomationTarget::insert && frozen.contains(lane.insert);
    });
    return {.name = source.name, .toMaster = !mixed.audioOut.channels.empty(), .track = std::move(track)};
}

}  // namespace

Json exportDynamicSong(ProjectController& controller, const Registry& registry, const Json& params) {
    const std::filesystem::path folder = registry.checkedPath(param<std::string>(params, "folder"), PathAccess::Write);
    const model::Document live = liveDocument(controller, audibleTracks(controller.project().document()));
    checkExportable(live);
    const double rate = controller.sampleRate();
    engine::Session mixed = mixSession(toSession(live, registry, controller.folder()), live);
    const model::Document freeze = freezeDocument(live);
    std::vector<Frozen> frozen;
    for (const engine::Track& track : mixed.tracks) {
        if (playsAudio(track)) {
            frozen.push_back({.trackId = track.id});
        }
    }
    const engine::Session freezing = freezeSession(toSession(freeze, registry, controller.folder()), frozen);
    std::vector<std::vector<engine::AudioClip>> clips(frozen.size());
    const std::vector<const model::Marker*> parts = model::parts(live);
    std::vector<RenderedPart> rendered;
    for (const model::Marker* part : parts) {
        PartAudio audio = renderPart(controller, registry, freeze, freezing, *part, frozen);
        std::vector<std::optional<engine::AudioClip>> sounding = partClips(audio, *part, frozen);
        const RenderedPart& done =
            rendered.emplace_back(RenderedPart{.audio = std::move(audio), .clips = std::move(sounding)});
        for (std::size_t index = 0; index < frozen.size(); ++index) {
            if (const std::optional<engine::AudioClip>& clip = done.clips[index]) {
                clips[index].push_back(*clip);
            }
        }
    }
    engine::Song song{.sampleRate = rate,
                      .tempo = live.tempo,
                      .masterGain = mixed.masterGain,
                      .panLaw = mixed.panLaw,
                      .parts = parts |
                               std::views::transform([](const model::Marker* part) { return songPart(*part); }) |
                               std::ranges::to<std::vector>(),
                      .params = live.gameParams | std::views::transform([](const model::GameParam& param) {
                                    return engine::SongParam{.id = param.id.value,
                                                             .name = param.name,
                                                             .minimum = param.min,
                                                             .maximum = param.max,
                                                             .defaultValue = param.defaultValue};
                                }) |
                                std::ranges::to<std::vector>(),
                      .tracks = {},
                      .masterInserts = mixed.masterInserts};
    for (const engine::Track& track : mixed.tracks) {
        const auto index = std::ranges::find(frozen, track.id, &Frozen::trackId) - frozen.begin();
        const model::Track* source = model::findTrack(live, model::TrackId{track.id});
        if (source == nullptr || (track.kind != engine::TrackKind::bus && std::cmp_equal(index, frozen.size()))) {
            continue;
        }
        song.tracks.push_back(songTrack(track, *source,
                                        std::cmp_less(index, frozen.size()) ? clips[static_cast<std::size_t>(index)]
                                                                            : std::vector<engine::AudioClip>{}));
    }
    checkPlayable(song);
    std::filesystem::create_directories(folder);
    for (const RenderedPart& part : rendered) {
        writePart(folder, part, rate);
    }
    const std::filesystem::path manifest = folder / "manifest.json";
    std::ofstream out(manifest);
    out << engine::songJson(song);
    if (!out.flush()) {
        throw AppError("cannot write " + manifest.string());
    }
    const auto files = engine::songAudioFiles(song).size();
    return {{"folder", folder.string()},
            {"manifest", manifest.string()},
            {"files", files},
            {"message", std::format("Exported {} parts and {} tracks to {} in {} audio files", song.parts.size(),
                                    song.tracks.size(), folder.filename().string(), files)}};
}

}  // namespace emerick::app
