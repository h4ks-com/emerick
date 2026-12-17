#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "emerick/core/midi.hpp"

namespace emerick::engine {

inline constexpr std::size_t kMidiChannels = 16;
inline constexpr std::size_t kMidiNotes = 128;
inline constexpr std::size_t kNoteMessageBytes = 3;

using MidiMessage3 = std::array<std::uint8_t, kNoteMessageBytes>;

constexpr std::size_t noteIndex(std::size_t channel, std::size_t pitch) { return channel * kMidiNotes + pitch; }
constexpr std::size_t noteChannel(std::size_t index) { return index / kMidiNotes; }
constexpr std::uint8_t notePitch(std::size_t index) { return static_cast<std::uint8_t>(index % kMidiNotes); }

// What a MIDI take holds down at a point: the notes still on, the sustain pedal, the modulation wheel and the pitch
// bend of each channel. A take that a cycle end cuts ends all of it there and the next take starts it again, the
// controllers only once the take plays or holds a note.
class HeldMidi {
public:
    void observe(std::span<const std::uint8_t> bytes) {
        if (bytes.size() < kNoteMessageBytes) {
            return;
        }
        const std::size_t channel = bytes[0] & 0x0FU;
        const auto type = static_cast<std::uint8_t>(bytes[0] & 0xF0U);
        if (type == core::midi::kNoteOn && bytes[2] > 0) {
            notes_[noteIndex(channel, bytes[1] & 0x7FU)] = bytes[2];
        } else if (type == core::midi::kNoteOn || type == core::midi::kNoteOff) {
            notes_[noteIndex(channel, bytes[1] & 0x7FU)] = 0;
        } else if (type == core::midi::kControlChange && bytes[1] == core::midi::kSustainCc) {
            sustain_[channel] = bytes[2];
        } else if (type == core::midi::kControlChange && bytes[1] == kModulationCc) {
            modulation_[channel] = bytes[2];
        } else if (type == core::midi::kPitchBend) {
            bend_[channel] = {bytes[1], bytes[2]};
        }
    }

    void clear() {
        notes_.fill(0);
        sustain_.fill(0);
        modulation_.fill(0);
        bend_.fill(kBendCenter);
    }

    [[nodiscard]] std::vector<MidiMessage3> noteReleases() const {
        std::vector<MidiMessage3> messages;
        for (std::size_t index = 0; index < notes_.size(); ++index) {
            if (notes_[index] > 0) {
                messages.push_back(
                    {static_cast<std::uint8_t>(core::midi::kNoteOff | noteChannel(index)), notePitch(index), 0});
            }
        }
        return messages;
    }

    [[nodiscard]] std::vector<MidiMessage3> controllerReleases() const {
        std::vector<MidiMessage3> messages;
        for (std::size_t channel = 0; channel < kMidiChannels; ++channel) {
            if (sustain_[channel] > 0) {
                messages.push_back(control(channel, core::midi::kSustainCc, 0));
            }
            if (modulation_[channel] > 0) {
                messages.push_back(control(channel, kModulationCc, 0));
            }
            if (bend_[channel] != kBendCenter) {
                messages.push_back(bend(channel, kBendCenter));
            }
        }
        return messages;
    }

    [[nodiscard]] std::vector<MidiMessage3> noteRestores() const {
        std::vector<MidiMessage3> messages;
        for (std::size_t index = 0; index < notes_.size(); ++index) {
            if (notes_[index] > 0) {
                messages.push_back({static_cast<std::uint8_t>(core::midi::kNoteOn | noteChannel(index)),
                                    notePitch(index), notes_[index]});
            }
        }
        return messages;
    }

    [[nodiscard]] std::vector<MidiMessage3> controllerRestores() const {
        std::vector<MidiMessage3> messages;
        for (std::size_t channel = 0; channel < kMidiChannels; ++channel) {
            if (sustain_[channel] > 0) {
                messages.push_back(control(channel, core::midi::kSustainCc, sustain_[channel]));
            }
            if (modulation_[channel] > 0) {
                messages.push_back(control(channel, kModulationCc, modulation_[channel]));
            }
            if (bend_[channel] != kBendCenter) {
                messages.push_back(bend(channel, bend_[channel]));
            }
        }
        return messages;
    }

private:
    using Bend = std::array<std::uint8_t, 2>;
    static constexpr std::uint8_t kModulationCc = 1;
    static constexpr Bend kBendCenter{0x00, 0x40};

    static MidiMessage3 control(std::size_t channel, std::uint8_t number, std::uint8_t value) {
        return {static_cast<std::uint8_t>(core::midi::kControlChange | channel), number, value};
    }
    static MidiMessage3 bend(std::size_t channel, const Bend& value) {
        return {static_cast<std::uint8_t>(core::midi::kPitchBend | channel), value[0], value[1]};
    }

    std::array<std::uint8_t, kMidiChannels * kMidiNotes> notes_{};
    std::array<std::uint8_t, kMidiChannels> sustain_{};
    std::array<std::uint8_t, kMidiChannels> modulation_{};
    std::array<Bend, kMidiChannels> bend_ = [] {
        std::array<Bend, kMidiChannels> centered{};
        centered.fill(kBendCenter);
        return centered;
    }();
};

}  // namespace emerick::engine
