#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "emerick/model/document.hpp"

namespace emerick::model {

enum class MishitReason : std::uint8_t { differsFromRepeats, tooShort, tooSoft, doubleStruck, neighbourKey };

std::string_view mishitReasonName(MishitReason reason);

struct Mishit {
    NoteId note;
    Ticks start = 0;
    int pitch = 0;
    std::vector<MishitReason> reasons;
};

struct MishitOptions {
    // The length of a section that repeats through the clip, or 0 for none. Notes are compared with the same spot in
    // the other repeats.
    Ticks sectionLength = 0;
};

// Flags the notes that look like wrong keys or weak hits: a note the other repeats of its section play differently, a
// note under a sixteenth of a beat long, a chord note 25 or more under the chord's median velocity, a pitch struck
// twice within an eighth of a beat, and a note a semitone from a louder note struck with it. Notes that most other
// repeats play the same way count as intended for tooShort, tooSoft and neighbourKey.
std::vector<Mishit> findMishits(const MidiClip& clip, const MishitOptions& options);

}  // namespace emerick::model
