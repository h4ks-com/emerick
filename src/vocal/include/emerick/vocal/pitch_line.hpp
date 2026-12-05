#pragma once

#include <vector>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// Seconds a note glides from the pitch of the note it follows directly.
inline constexpr double kGlideSeconds = 0.06;

[[nodiscard]] double hertzOf(double midiNote);

// The pitch line the notes ask for over the phrase's length, as fractional MIDI notes per kCurveStep: each note's
// pitch, a glide from the note it follows directly, and NaN where no note sounds.
[[nodiscard]] std::vector<double> notePitchLine(const Phrase& phrase);

// line with the phrase's pitchOffset cents added where both have a value.
[[nodiscard]] std::vector<double> withPitchOffset(std::vector<double> line, const Phrase& phrase);

}  // namespace emerick::vocal
