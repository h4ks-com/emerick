#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "emerick/engine/song.hpp"
#include "emerick/engine/sound_files.hpp"

namespace emerick::engine {

class Engine;
class OfflineBackend;

// Plays an exported dynamic song through the engine on the caller's thread, with no thread of its own. It plays once
// every audio file the song names has its decoded audio.
class Player {
public:
    static constexpr Frames kBlockFrames = 512;

    // Throws std::invalid_argument for a song the engine cannot play.
    explicit Player(Song song);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    Player(Player&&) = delete;
    Player& operator=(Player&&) = delete;

    [[nodiscard]] const Song& song() const { return song_; }
    // Throws std::invalid_argument for a file the song does not name or audio at another sample rate.
    void setAudio(const std::string& file, DecodedSound sound);
    // Starts the part, by id or name, from its start, after a few silent blocks that drop what still rang. Throws
    // std::invalid_argument for an unknown part, and std::logic_error while audio is missing.
    void play(std::string_view part);
    void stop();
    // Moves to the part the event's trigger leads to, at the trigger's timing. Returns false when no trigger matches or
    // the event leads to the part that already plays.
    bool event(std::string_view name);
    // Throws std::invalid_argument for an unknown parameter.
    void setParam(std::string_view idOrName, double value);
    void setSeed(std::uint64_t seed);
    // Renders interleaved stereo frames in blocks of kBlockFrames from the start of out.
    void render(std::span<float> out);
    [[nodiscard]] bool playing() const;
    [[nodiscard]] const SongPart* playingPart() const;
    // The part the waiting change leads to, the via part first while it waits.
    [[nodiscard]] const SongPart* queuedPart() const;

private:
    void ensureSession();

    Song song_;
    MemorySoundFiles* files_ = nullptr;
    OfflineBackend* backend_ = nullptr;
    std::unique_ptr<Engine> engine_;
    bool built_ = false;
};

}  // namespace emerick::engine
