#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/model/document.hpp"
#include "emerick/vocal/track_phrases.hpp"

namespace emerick::vocal {

inline constexpr double kMaxPitchCents = 2400.0;

// A point of the path the pointer draws with the pitch tool, in ticks from the clip start and fractional MIDI notes.
struct PathPoint {
    core::Ticks tick = 0;
    double note = 0.0;
};

// The pitch offset a drawn path asks for: at each point over a note, the cents from the note's pitch to the pointer's,
// one point per tick, sorted by tick, the later point winning where the path doubles back.
[[nodiscard]] std::vector<PitchPoint> pathOffset(const std::vector<PathPoint>& path,
                                                 const std::vector<model::Note>& notes);

// The existing curve with drawn in place of its points over drawn's tick range, keeping the offset existing gives
// right before and after that range.
[[nodiscard]] std::vector<PitchPoint> mergePitchPoints(const std::vector<PitchPoint>& existing,
                                                       const std::vector<PitchPoint>& drawn);

// The existing curve with no offset from `from` to `to`, keeping the offset it gives outside that range.
[[nodiscard]] std::vector<PitchPoint> erasePitchPoints(const std::vector<PitchPoint>& existing, core::Ticks from,
                                                       core::Ticks to);

// The lyric of each note that text sings, in order. Spaces part the words, and a word with hyphens such as "hel-lo"
// sings as the whole word on its first note and "+" on each later syllable, which the singers read as the next
// syllable of the word. A word that already starts with "+", or is "-", stays as typed. In "zh" each Chinese character
// of a word made of them sings on its own note, and in "ja", or for any word with kana, a word sings a note per mora of
// its reading, with っ on the note before.
[[nodiscard]] std::vector<std::string> lyricsOf(std::string_view text, std::string_view language = {});

// The notes in the order lyrics go onto them: by start, the higher pitch first.
[[nodiscard]] std::vector<model::Note> notesInSingingOrder(std::vector<model::Note> notes);

}  // namespace emerick::vocal
