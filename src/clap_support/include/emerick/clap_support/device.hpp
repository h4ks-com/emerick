#pragma once

#include <clap/clap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "emerick/core/time.hpp"

// What the note effects the app ships share: the handoff of what the main thread builds to the audio thread, the host
// transport in core ticks, and the CLAP state streams.
namespace emerick::clap_support {

// A block that starts more than this far from where the last one ended follows a locate or a cycle jump.
inline constexpr double kJumpTolerance = 1.0;
// The host's beat positions carry rounding, so a loop end a hair past a frame still lands on it.
inline constexpr double kFrameEpsilon = 1e-6;

// CLAP hands every event as its header, and the type in that header says which struct it starts.
template <typename Event>
const Event& eventAs(const clap_event_header* header) {
    return *reinterpret_cast<const Event*>(header);
}

// The main thread hands a new value over through pending; the audio thread takes it while retired is empty and leaves
// the one it played there for the main thread to free, so the audio thread never frees.
template <typename Value>
class Handoff {
public:
    Handoff() = default;
    ~Handoff() {
        freeRetired();
        std::unique_ptr<Value>{pending_.exchange(nullptr)}.reset();
    }
    Handoff(const Handoff&) = delete;
    Handoff& operator=(const Handoff&) = delete;
    Handoff(Handoff&&) = delete;
    Handoff& operator=(Handoff&&) = delete;

    // Main thread.
    void freeRetired() { std::unique_ptr<Value>{retired_.exchange(nullptr)}.reset(); }

    // Main thread.
    void publish(std::unique_ptr<Value> next) {
        freeRetired();
        std::unique_ptr<Value>{pending_.exchange(next.release())}.reset();
    }

    // Audio thread: true when it swapped a new value into current, after which the main thread should free the old one.
    bool adopt(std::unique_ptr<Value>& current) {
        if (retired_.load(std::memory_order_acquire) != nullptr) {
            return false;
        }
        Value* next = pending_.exchange(nullptr, std::memory_order_acq_rel);
        if (next == nullptr) {
            return false;
        }
        retired_.store(current.release(), std::memory_order_release);
        current.reset(next);
        return true;
    }

private:
    std::atomic<Value*> pending_{nullptr};
    std::atomic<Value*> retired_{nullptr};
};

// The host transport at the block's first frame, in core ticks.
struct TransportBlock {
    std::uint32_t frames = 0;
    bool playing = false;
    double ticks = 0.0;
    double ticksPerFrame = 0.0;
    core::Ticks ticksPerBar = core::kTicksPerQuarter * 4;
    bool looping = false;
    double loopStart = 0.0;
    double loopEnd = 0.0;
};

inline TransportBlock transportBlock(const clap_process* process, double sampleRate) {
    TransportBlock block{.frames = process->frames_count};
    const clap_event_transport* transport = process->transport;
    if (transport == nullptr) {
        return block;
    }
    const auto ticks = [](clap_beattime beats) {
        return static_cast<double>(beats) * core::kTicksPerQuarter / CLAP_BEATTIME_FACTOR;
    };
    const std::uint32_t flags = transport->flags;
    const bool timed = (flags & CLAP_TRANSPORT_HAS_TEMPO) != 0 && (flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) != 0;
    block.playing = timed && (flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
    block.ticks = ticks(transport->song_pos_beats);
    block.ticksPerFrame = transport->tempo / 60.0 * core::kTicksPerQuarter / sampleRate;
    if ((flags & CLAP_TRANSPORT_HAS_TIME_SIGNATURE) != 0 && transport->tsig_denom > 0) {
        block.ticksPerBar = core::kTicksPerQuarter * 4 * transport->tsig_num / transport->tsig_denom;
    }
    block.looping = (flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE) != 0;
    block.loopStart = ticks(transport->loop_start_beats);
    block.loopEnd = ticks(transport->loop_end_beats);
    return block;
}

// One MIDI note port in and one out, named for the device.
inline bool notePort(std::uint32_t index, bool isInput, clap_note_port_info* info, std::string_view inputName,
                     std::string_view outputName) {
    if (index != 0) {
        return false;
    }
    *info = {};
    info->id = isInput ? 0 : 1;
    info->supported_dialects = CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_MIDI;
    const std::string_view name = isInput ? inputName : outputName;
    std::ranges::copy(name.substr(0, std::size(info->name) - 1), std::begin(info->name));
    return true;
}

inline constexpr clap_plugin_audio_ports kNoAudioPorts{
    [](const clap_plugin*, bool) -> std::uint32_t { return 0; },
    [](const clap_plugin*, std::uint32_t, bool, clap_audio_port_info*) { return false; }};

inline bool writeAll(const clap_ostream* stream, std::string_view text) {
    while (!text.empty()) {
        const std::int64_t count = stream->write(stream, text.data(), text.size());
        if (count <= 0) {
            return false;
        }
        text.remove_prefix(static_cast<std::size_t>(count));
    }
    return true;
}

// Nullopt when the stream fails.
inline std::optional<std::string> readAll(const clap_istream* stream) {
    std::string text;
    std::array<char, 4096> chunk{};
    for (;;) {
        const std::int64_t count = stream->read(stream, chunk.data(), chunk.size());
        if (count < 0) {
            return std::nullopt;
        }
        if (count == 0) {
            return text;
        }
        text.append(chunk.data(), static_cast<std::size_t>(count));
    }
}

}  // namespace emerick::clap_support
