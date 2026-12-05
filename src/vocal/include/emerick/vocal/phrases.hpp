#pragma once

#include <vector>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// A rest at least this long ends a phrase.
inline constexpr double kPhraseGapSeconds = 0.3;
// A phrase starts this long before its first note, so a singer has room for the consonants before the beat.
inline constexpr double kLeadInSeconds = 0.2;
// A phrase runs this long past its last note, or up to the next phrase when that starts sooner.
inline constexpr double kTailSeconds = 0.3;

struct TimedPhrase {
    // Seconds from the song start.
    double start = 0.0;
    Phrase phrase;
};

// Splits notes, in seconds from the song start and in any order, into phrases at rests of at least kPhraseGapSeconds.
// A note that overlaps the next one ends where that one starts. Each phrase holds its notes from the phrase start,
// its length and nothing else.
[[nodiscard]] std::vector<TimedPhrase> splitPhrases(std::vector<SungNote> notes);

}  // namespace emerick::vocal
