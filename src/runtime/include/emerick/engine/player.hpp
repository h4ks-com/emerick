#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "emerick/engine/song.hpp"
#include "emerick/engine/sound_files.hpp"

namespace emerick::engine {

class Engine;
class PlayerBackend;

// Plays an exported dynamic song through the engine on the caller's thread, with no thread of its own. It plays once
// every audio file the song names has its decoded audio. One thread at a time calls it: render can run in an audio
// callback, and the other calls then run between renders.
class Player {
public:
    static constexpr Frames kBlockFrames = 512;
    static constexpr Frames kSettleBlocks = 16;

    explicit Player(Song song);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    Player(Player&&) = delete;
    Player& operator=(Player&&) = delete;

    [[nodiscard]] const Song& song() const { return song_; }
    // Takes each file once. Throws std::invalid_argument for a file the song does not name or audio at another sample
    // rate, and std::logic_error for a file already given.
    void setAudio(const std::string& file, DecodedSound sound);
    // We drop kSettleBlocks stopped blocks first so faders and lanes reach their values at the part's start. Throws
    // std::invalid_argument for an unknown part, and std::logic_error while audio is missing.
    void play(std::string_view part);
    void stop();
    // Starts a part as play does while nothing plays. While a part plays, the change waits for sync, and via, when it
    // names a part, plays once on the way. Throws std::invalid_argument for an unknown part.
    void request(std::string_view part, PartSync sync, std::string_view via);
    // Moves to the part the event's trigger leads to, at the trigger's timing. Returns false when no trigger matches or
    // the event leads to the part that already plays.
    bool event(std::string_view name);
    // Takes effect from the first frame when set before play. Throws std::invalid_argument for an unknown parameter or
    // a value that is not finite.
    void setParam(std::string_view idOrName, double value);
    void setSeed(std::uint64_t seed);
    // Renders interleaved stereo frames in blocks of kBlockFrames from the start of out. Once play returned it neither
    // allocates nor locks, so it is safe in an audio callback.
    void render(std::span<float> out);
    [[nodiscard]] bool playing() const;
    [[nodiscard]] const SongPart* playingPart() const;
    // The part the waiting change leads to, the via part first while it waits.
    [[nodiscard]] const SongPart* queuedPart() const;
    // The tick at which the waiting change plays, or none.
    [[nodiscard]] std::optional<Ticks> queuedAtTicks() const;
    // The playhead in the song's ticks, which is 0 while nothing plays.
    [[nodiscard]] Ticks positionTicks() const;

private:
    void ensureSession();

    Song song_;
    MemorySoundFiles* files_ = nullptr;
    PlayerBackend* backend_ = nullptr;
    std::unique_ptr<Engine> engine_;
    std::map<std::string, float> params_;
    bool built_ = false;
};

}  // namespace emerick::engine
