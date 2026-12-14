#pragma once

#include <cstddef>
#include <cstdint>

#include "emerick/model/document.hpp"

namespace emerick::model {

inline constexpr Ticks kDefaultSustainOverlap = core::kTicksPerQuarter / 32;
inline constexpr Ticks kDefaultRetriggerGap = core::kTicksPerQuarter / 48;

enum class SustainMode : std::uint8_t { pedal, legato };

struct SustainOptions {
    SustainMode mode = SustainMode::pedal;
    // How far a legato note runs past the next onset it rings into.
    Ticks overlap = kDefaultSustainOverlap;
    // How long before a repeated pitch starts the note before it ends.
    Ticks retriggerGap = kDefaultRetriggerGap;
};

struct SustainResult {
    std::size_t notesChanged = 0;
    std::size_t pedalEventsRemoved = 0;
};

// Pedal turns every sustain pedal (CC 64) down and up into note lengths and removes the pedal events: a note released
// while its channel's pedal is down lasts until the pedal comes up. Legato makes each chord ring until the next chord
// starts plus the overlap, and each bass note until the next bass note starts. A single note, and the lowest note of a
// chord that sits an octave or more under the rest, is a bass note. Both modes end a note retriggerGap before the same
// pitch starts again, and keep notes inside the clip.
SustainResult bakeSustain(MidiClip& clip, const SustainOptions& options);

}  // namespace emerick::model
