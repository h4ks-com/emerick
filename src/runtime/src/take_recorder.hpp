#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "emerick/engine/session.hpp"
#include "emerick/engine/sound_files.hpp"
#include "held_midi.hpp"
#include "spsc_ring.hpp"

namespace emerick::engine {

class TakeInbox {
public:
    void add(RecordedTake take);
    std::vector<RecordedTake> take();

private:
    std::mutex mutex_;
    std::vector<RecordedTake> takes_;
};

// We call begin, the writes and end on the audio thread and poll on the writer thread, which writes WAV or collects
// MIDI. An audio take skips its first captureOffset frames, the round trip from our output back to our input, so it
// lines up with what the player heard. The UI thread reads the take in progress through takeProgress.
//
// With a cycle, one input stream runs on across each wrap and the writer cuts it into takes: an audio take ends at the
// wrap shifted by the same latency its first take skips, so every pass lines up with what the player heard, and a MIDI
// event carries the pass it belongs to, so a note held across a wrap ends at the cycle end and starts again at the
// cycle start in the next take.
class TakeRecorder {
public:
    TakeRecorder(std::string trackId, TrackKind kind, int channels, double sampleRate, Frames maxBlock,
                 Frames captureOffset, std::filesystem::path folder, TakeInbox& inbox, SoundFiles& files);
    ~TakeRecorder();
    TakeRecorder(const TakeRecorder&) = delete;
    TakeRecorder& operator=(const TakeRecorder&) = delete;
    TakeRecorder(TakeRecorder&&) = delete;
    TakeRecorder& operator=(TakeRecorder&&) = delete;

    [[nodiscard]] bool recording() const { return recording_; }
    // A positive delay starts an audio take with that many frames of silence, a negative one skips them. A cycle whose
    // end is after its start makes the take run in passes.
    void begin(Ticks startTick, Frames delay, Ticks cycleStart, Ticks cycleEnd);
    void writeAudio(std::span<const float* const> channels, Frames frames);
    // The next audio frame starts the next pass.
    void wrap();
    void writeMidi(Ticks tick, std::uint32_t pass, std::span<const std::uint8_t> bytes);
    void countLostMidi(std::uint32_t events) { lostMidi_ += events; }
    void end(std::uint32_t pass);

    void poll();
    // What the take in progress gained since the last call, or nothing while no take runs.
    std::optional<TakeProgress> takeProgress();

private:
    enum class Kind : std::uint8_t { begin, cycle, audio, wrap, midi, end };
    // Audio frames we could not push are owed, and the writer writes them as silence before the next record.
    struct Header {
        Kind kind = Kind::begin;
        // Frames of an audio record, or bytes of a MIDI record.
        std::uint32_t size = 0;
        Frames owedFrames = 0;
    };
    struct BeginRecord {
        Ticks startTick = 0;
        // How far an audio take moves earlier (positive) or later (negative) against the input stream.
        Frames shift = 0;
    };
    struct CycleRecord {
        Ticks start = 0;
        Ticks end = 0;
    };
    struct WrapRecord {
        // The input frames the audio thread saw from the take's start up to the wrap.
        Frames inputFrames = 0;
    };
    struct MidiRecord {
        Ticks tick = 0;
        std::uint32_t pass = 0;
    };
    struct EndRecord {
        std::uint32_t pass = 0;
        std::uint32_t lostMidi = 0;
    };
    template <class Body>
    struct Record {
        Header header;
        Body body;
    };
    static constexpr std::size_t kMaxPendingWraps = 8;

    template <class Head, class T = std::uint8_t>
    bool writeKeepingRoomForEnd(const Head& head, std::span<const T> payload = {});
    void start(Ticks startTick);
    void writeSilence(Frames frames);
    void writeZeros(Frames frames);
    void readSamples(std::uint32_t frames);
    void addToStream(std::span<const float> samples);
    void drain(bool final);
    void emit(Frames frames);
    void writeToFile(std::uint32_t frames);
    void advanceMidiPass(std::uint32_t to);
    void restoreControllers();
    void addMidi(Ticks tick, std::span<const std::uint8_t> bytes);
    void flushWraps();
    void addPeaks(std::uint32_t frames, std::vector<float>& channelPeaks);
    void markDamaged(std::string error);
    void finish();
    void closeTake();

    std::string trackId_;
    TrackKind trackKind_;
    int channels_;
    double sampleRate_;
    Frames captureOffset_;
    std::filesystem::path folder_;
    TakeInbox& inbox_;
    SoundFiles& files_;
    SpscRing ring_;

    bool recording_ = false;
    Frames framesToSkip_ = 0;
    Frames owedFrames_ = 0;
    Frames inputFrames_ = 0;
    std::array<Frames, kMaxPendingWraps> pendingWraps_{};
    std::size_t pendingWrapCount_ = 0;
    std::uint32_t lostMidi_ = 0;
    std::vector<float> interleaved_;

    std::optional<RecordedTake> take_;
    std::unique_ptr<SoundWriter> file_;
    std::vector<float> samples_;
    std::vector<std::uint8_t> bytes_;

    // The writer thread cuts the audio stream into passes. The tail keeps the last frames the writer has not written,
    // which a cut before the newest frames needs, and a cut waits here until the stream reaches it.
    Frames shift_ = 0;
    Ticks cycleStart_ = 0;
    Ticks cycleEnd_ = 0;
    std::uint32_t pass_ = 0;
    Frames streamFrames_ = 0;
    std::vector<float> tail_;
    std::deque<Frames> cuts_;
    bool startPending_ = false;
    HeldMidi held_;
    bool controllersInTake_ = true;

    std::uint64_t takes_ = 0;
    Frames peakFrames_ = 0;
    float peakLow_ = 0.0F;
    float peakHigh_ = 0.0F;
    std::mutex progressMutex_;
    std::optional<TakeProgress> progress_;
};

}  // namespace emerick::engine
