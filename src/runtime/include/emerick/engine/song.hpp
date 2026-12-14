#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/engine/part_change.hpp"
#include "emerick/engine/session.hpp"

namespace emerick::engine {

// The manifest of an exported dynamic song. Tracks hold their audio frozen per part as clips and keep the built-in
// inserts after the freeze, the fader, pan, sends, buses and the master live.
inline constexpr int kSongFormat = 1;

struct SongTrigger {
    std::string event;
    std::optional<std::string> from;
    PartSync when = PartSync::bar;
    std::optional<std::string> via;
};

struct SongFollow {
    std::string to;
    std::uint32_t chance = 1;
    std::optional<std::string> via;
};

struct SongPart {
    std::string id;
    std::string name;
    std::string role;
    TimeRange range;
    bool loops = true;
    std::vector<SongTrigger> triggers;
    std::vector<SongFollow> follows;
};

struct SongParam {
    std::string id;
    std::string name;
    double minimum = 0.0;
    double maximum = 1.0;
    double defaultValue = 0.0;
};

// A track's audio clips name their audio files, and its signal plays to the master when toMaster is set.
struct SongTrack {
    std::string name;
    bool toMaster = false;
    Track track;
};

struct Song {
    double sampleRate = 48000.0;
    core::TempoMap tempo;
    float masterGain = 1.0F;
    PanLaw panLaw = PanLaw::compensated;
    std::vector<SongPart> parts;
    std::vector<SongParam> params;
    std::vector<SongTrack> tracks;
    // Built-in effects on the first two outputs before the master gain, once for the whole game mix.
    std::vector<Insert> masterInserts;
};

std::string songJson(const Song& song);
// Throws std::invalid_argument, or nlohmann::json's exceptions for text that is not the manifest's JSON.
Song parseSong(std::string_view text);

// Every audio file the song's clips name, once each.
std::vector<std::string> songAudioFiles(const Song& song);
// The session that plays the song on the first two channels of device.
Session songSession(const Song& song, const std::string& device);

const SongPart* findSongPart(const Song& song, std::string_view idOrName);
// The last part holding the tick.
const SongPart* songPartAt(const Song& song, Ticks tick);
const SongParam* findSongParam(const Song& song, std::string_view idOrName);
PartChange songPartChange(const SongPart& part, PartSync sync);
// The change a game event makes while the part playing plays, as model::moveForEvent decides it: none when no trigger
// matches, or when the event leads to the part that plays while settled, with no other change waiting.
std::optional<PartChange> songEventChange(const Song& song, std::string_view event, const SongPart* playing,
                                          bool settled);

}  // namespace emerick::engine
