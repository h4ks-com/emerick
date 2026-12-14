#pragma once

#include <readerwritercircularbuffer.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/engine/audio_backend.hpp"
#include "snapshot.hpp"
#include "spsc_ring.hpp"

namespace emerick::engine {

class RenderPipeline;

inline constexpr std::size_t kCommandCapacity = 1024;
inline constexpr std::size_t kRetiredCapacity = 64;
inline constexpr std::size_t kRetiredPreviewCapacity = 8;
inline constexpr std::size_t kMaxTrackIdLength = 64;
inline constexpr std::size_t kMetronomeVoices = 16;
inline constexpr std::size_t kOutgoingMidiBytes = std::size_t{1} << 18;
inline constexpr Frames kNoPartJump = -1;

// A message the UI thread sends to an output port or a track's instrument, followed by the port or track id and the
// message bytes.
struct OutgoingMidiHeader {
    std::uint32_t targetIdSize = 0;
    std::uint32_t size = 0;
    bool toInstrument = false;
};

struct Command {
    enum class Type : std::uint8_t {
        play,
        stop,
        locate,
        record,
        mute,
        solo,
        arm,
        gain,
        pan,
        panic,
        previewMetronome,
        changePart,
        setFollowSeed,
        gameParam
    };
    Type type = Type::play;
    std::array<char, kMaxTrackIdLength> trackId{};
    std::size_t trackIdLength = 0;
    Ticks ticks = 0;
    float gain = 1.0F;
    float pan = 0.0F;
    std::array<char, kMaxTrackIdLength> gameId{};
    std::size_t gameIdLength = 0;
    float value = 0.0F;
    bool on = false;
    PartChange part = {};
    std::uint64_t seed = 0;

    [[nodiscard]] std::string_view game() const { return {gameId.data(), gameIdLength}; }
    [[nodiscard]] std::string_view track() const { return {trackId.data(), trackIdLength}; }
};

// A part of a dynamic song. One that loops takes the cycle's place, and one that does not plays straight on.
struct PlayingPart {
    TimeRange ticks;
    Frames start = 0;
    Frames end = 0;
    bool loops = false;
};

// When the timeline reaches at, it jumps to the part's start.
struct PartJump {
    Frames at = 0;
    PlayingPart part;
};

// A metronome sound that is playing; position counts frames from its start and is negative before it.
struct MetronomeVoice {
    DrumVoice voice = DrumVoice::beat;
    Frames position = 0;
    float gain = 0.0F;
    bool active = false;
};

// A rendered sound that plays once into a track's mix, before its inserts and fader.
struct PreviewSound {
    std::string trackId;
    std::vector<std::vector<float>> channels;
    Frames position = 0;
};

struct RealtimeState {
    std::atomic<Snapshot*> pending{nullptr};
    moodycamel::BlockingReaderWriterCircularBuffer<Snapshot*> retired{kRetiredCapacity};
    moodycamel::BlockingReaderWriterCircularBuffer<Command> commands{kCommandCapacity};
    std::atomic<Frames> publishedFrame{0};
    std::atomic<bool> publishedPlaying{false};
    std::atomic<std::uint64_t> locatesApplied{0};
    // The UI thread writes messages here before the command that should follow them.
    SpscRing outgoingMidi{kOutgoingMidiBytes};
    std::atomic<PreviewSound*> pendingPreview{nullptr};
    moodycamel::BlockingReaderWriterCircularBuffer<PreviewSound*> retiredPreviews{kRetiredPreviewCapacity};
    // Set before the audio thread takes a pending preview and cleared once it retires it, so the UI thread never
    // closes the stream under a preview.
    std::atomic<bool> previewSounding{false};
    // Set by the UI thread when it asks for a metronome preview and cleared once the preview ends.
    std::atomic<bool> metronomePreviewing{false};
    std::atomic<Frames> publishedPartJump{kNoPartJump};
    // The start tick of the part the waiting jump leads to, which a follow action or a via part picks on this thread.
    std::atomic<Ticks> publishedPartJumpTarget{0};

    // The audio thread owns everything below while the stream is open.
    Snapshot* current = nullptr;
    Frames frame = 0;
    bool transportPlaying = false;
    // We send Start after the events at the start frame, so a keyboard has its Style section and chord before it
    // starts.
    bool startPending = false;
    bool recordEnabled = false;
    bool taking = false;
    Frames takeStartFrame = 0;
    // Recording with the cycle on crosses the cycle end up to kMaxTakeWraps times in a block. A wrap keeps its offset
    // in the block and where it falls on the timeline as if playback ran straight on, so a MIDI event tells which pass
    // it belongs to.
    struct TakeWrap {
        Frames offset = 0;
        Frames frame = 0;
    };
    static constexpr std::size_t kMaxTakeWraps = 16;
    std::array<TakeWrap, kMaxTakeWraps> takeWraps{};
    std::size_t takeWrapCount = 0;
    std::uint32_t takePass = 0;
    // The cycle a take started with inside, which it keeps looping when the cycle changes while it records. A take
    // that started with the cycle off, or past its end, never loops.
    struct TakeCycle {
        bool active = false;
        CycleBounds bounds;
    };
    TakeCycle takeCycle;
    // Where the last wrap of the previous block fell in this block's frames, for events that happened just before it.
    std::optional<Frames> takePreviousWrap;
    // Frames from the last wrap to the end of the previous block, or kNoWrap.
    static constexpr Frames kNoWrap = std::numeric_limits<Frames>::max();
    Frames takeSinceWrap = kNoWrap;
    Frames countInLeft = 0;
    Frames metronomePreviewLeft = 0;
    // Counts frames while stopped, so the clock we send then keeps its pulse spacing.
    Frames stoppedClockFrame = 0;
    std::optional<PlayingPart> part;
    std::optional<PartJump> partJump;
    // A change through a fill takes this jump at the fill's end.
    std::optional<PartJump> partJumpAfter;
    std::uint64_t followRandom = kDefaultFollowSeed;
    std::array<MetronomeVoice, kMetronomeVoices> metronomeVoices{};
    const DrumSounds* voiceSounds = nullptr;
    PreviewSound* preview = nullptr;
    // Set only for an offline render, which mixes each block's buses on a thread of their own.
    RenderPipeline* pipeline = nullptr;
    // The master gain the last block ended on, so a master fader move ramps; empty until the first block.
    std::optional<float> masterGain;
};

void processBlock(RealtimeState& state, const AudioBlock& block);

}  // namespace emerick::engine
