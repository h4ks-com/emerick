#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/engine/audio_backend.hpp"
#include "emerick/engine/midi_backend.hpp"
#include "emerick/engine/part_change.hpp"
#include "emerick/engine/session.hpp"
#include "emerick/engine/sound_files.hpp"

namespace emerick::engine {

struct TransportPosition {
    Frames frames = 0;
    Ticks ticks = 0;
};

// Meters show at most this many channels; the last one also shows every channel beyond it.
inline constexpr std::size_t kMeterChannels = 2;

struct LevelReading {
    std::string trackId;
    std::vector<float> peaks;  // the loudest sample per metered channel since the last reading
    bool clipped = false;      // a sample reached full scale since the last reading
};

float fadeGain(Frames local, Frames length, Frames fadeIn, Frames fadeOut, core::FadeCurve inCurve = {},
               core::FadeCurve outCurve = {});

struct StereoGains {
    float left = 1.0F;
    float right = 1.0F;
};

StereoGains panGains(float pan, PanLaw law);

struct GainReduction {
    std::string insertId;
    float db = 0.0F;  // zero or below
};

inline constexpr auto kStreamStall = std::chrono::seconds{2};

// We call every method from the UI thread, and the audio thread runs only the backend callback.
class Engine {
public:
    struct Options {
        double sampleRate = 48000.0;
        Frames blockFrames = 256;
        // Frames an audio take skips beyond the round trip the device reports, for devices that report it wrong.
        Frames recordingDelay = 0;
        // Mixes the buses of each block on a thread of their own while the tracks play the next block. A block then
        // waits for that thread and its output comes out a block late, so only an offline render sets it.
        bool pipelineBuses = false;
        // Without worker threads, the thread that runs the audio callback also reads the clips ahead before each block
        // and writes takes and sends MIDI after it, and every call applies at once, so a build with one thread plays
        // the same. Every call then comes from that one thread, since the workers' sets take no lock.
        bool workerThreads = true;
    };

    Engine(std::unique_ptr<AudioBackend> audio, std::unique_ptr<MidiBackend> midi, std::unique_ptr<SoundFiles> files,
           Options options);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine(Engine&&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine& operator=(Engine&&) = delete;

    // We swap the session in at the next block and list every clip we skip in sessionErrors. A device that cannot
    // run at the engine's sample rate throws before the open stream changes. We open the devices the outputs route
    // to and the inputs of armed and monitored tracks, and only while the transport runs or a track listens live.
    void setSession(Session session);
    // Closes the stream once the transport stopped and no track listens live, so other apps have the devices to
    // themselves.
    void releaseIdleStream();
    // A warm engine opens its stream now and keeps it open while stopped, so Play starts without opening devices.
    void keepWarm(bool value);

    // We list devices once at startup and again on refreshDevices, so reading these never asks the hardware.
    [[nodiscard]] const std::vector<AudioDeviceInfo>& audioDevices() const;
    [[nodiscard]] const std::vector<MidiPortInfo>& midiPorts() const;
    // True once a backend reported a device change after the last listing.
    [[nodiscard]] bool devicesChanged() const;
    // Whether the audio backend records from the machine's own inputs, as opposed to a test or null backend.
    [[nodiscard]] bool capturesFromHardware() const;
    void refreshDevices();

    void play();
    void stop();
    void locate(Ticks ticks);
    // While playing, the change waits for its sync and replaces any change that still waits. While stopped, the
    // playhead moves to the part now, so play starts it. A locate or stop ends the part loop.
    void changePart(const PartChange& change);
    // Seeds the draw a part's follow actions make, so the same seed gives the same walk through the parts.
    void setFollowSeed(std::uint64_t seed);
    // Where the waiting part change happens, if one waits.
    [[nodiscard]] std::optional<Ticks> pendingPartChange() const;
    // The start of the part the waiting change leads to, which is the via part until it plays and then the part after
    // it, and the part a follow action picked.
    [[nodiscard]] std::optional<Ticks> pendingPartTarget() const;
    // Queues bytes on an output port the session uses, ahead of whatever the next play or locate sends, so a chase
    // reaches the device before Start. A port the session does not use drops them; a message over 64 KiB throws.
    void sendMidi(std::string_view portId, std::span<const std::uint8_t> bytes);
    // Plays a channel message or a sysex on the track's instrument while the track is audible. A note it starts ends
    // with the track's other notes on stop and panic.
    void sendInstrumentMidi(std::string_view trackId, std::span<const std::uint8_t> bytes);
    // Plays the channels once into the track's mix before its inserts and fader, from the next block, and replaces any
    // preview that plays. Opens the stream while stopped, and keeps it open until the preview ends.
    void playPreview(std::string_view trackId, std::vector<std::vector<float>> channels);
    [[nodiscard]] bool previewPlaying() const;
    // Plays two bars of the metronome sound from bar 1 at the project tempo while stopped. Play, record and stop end
    // it.
    void previewMetronome();
    // Sends Stop to the clock ports, releases the notes the tracks hold, and sends sustain off, all sound off and all
    // notes off on every channel of every output port the session uses, then reopens an open stream. It works while
    // stopped.
    void panic();
    void setRecording(bool on);
    void setMute(std::string_view trackId, bool mute);
    void setSolo(std::string_view trackId, bool solo);
    void setArmed(std::string_view trackId, bool armed);
    void setGain(std::string_view trackId, float gain);
    void setPan(std::string_view trackId, float pan);
    // Sets a game parameter of the session, which the game lanes over it follow with a short ease. Throws for an
    // unknown id.
    void setGameParam(std::string_view id, float value);

    [[nodiscard]] TransportPosition position() const;
    [[nodiscard]] bool playing() const;
    [[nodiscard]] const StreamLayout& layout() const;
    [[nodiscard]] bool streamOpen() const;
    // Returns true once when the open stream made no callback for kStreamStall while the transport runs or a track
    // listens live. We then close the stream and stop the transport, so every take in flight finishes.
    bool watchStream(std::chrono::steady_clock::time_point now);
    // True from a stall until the stream calls back again.
    [[nodiscard]] bool streamStalled() const;
    [[nodiscard]] const std::vector<SessionError>& sessionErrors() const;
    // The frames every track plays later by, so the tracks line up with the one whose plugins delay it the most.
    [[nodiscard]] Frames latencyCompensation() const;
    // True once every locate has reached the audio thread and every clip has its read-ahead filled from there and
    // refilled since it last played.
    [[nodiscard]] bool readAheadReady() const;
    // Frames the output comes late behind the timeline: a block with pipelineBuses, else 0.
    [[nodiscard]] Frames outputDelay() const;
    // True once the sender has sent every MIDI message the audio thread queued.
    [[nodiscard]] bool midiFlushed() const;
    // Returns the takes finished since the last call.
    std::vector<RecordedTake> takeRecordings();
    // Finishes on the calling thread every take the audio thread has ended, so takeRecordings returns them at once. A
    // MIDI take that recorded nothing never reaches takeRecordings.
    void finishEndedTakes();
    // Returns what every take in progress gained since the last call.
    std::vector<TakeProgress> takeProgress();
    // Reads and resets the input level of every audio track with an input.
    std::vector<LevelReading> takeInputLevels();
    // Reads and resets the deepest gain reduction of every compressor insert.
    std::vector<GainReduction> takeGainReductions();
    // Reads and resets the post-fader output level of every track with an audio output, and of the master under an
    // empty track id.
    std::vector<LevelReading> takeOutputLevels();

    [[nodiscard]] AudioBackend& audio();
    [[nodiscard]] MidiBackend& midi();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace emerick::engine
