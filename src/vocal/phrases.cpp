#include "emerick/vocal/phrases.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace emerick::vocal {

namespace {

double endOf(const SungNote& note) { return note.start + note.length; }

}  // namespace

std::vector<TimedPhrase> splitPhrases(std::vector<SungNote> notes) {
    std::ranges::stable_sort(notes, {}, &SungNote::start);
    for (std::size_t index = 0; index + 1 < notes.size(); ++index) {
        notes[index].length = std::min(notes[index].length, notes[index + 1].start - notes[index].start);
    }
    std::erase_if(notes, [](const SungNote& note) { return note.length <= 0.0; });

    std::vector<std::vector<SungNote>> groups;
    for (SungNote& note : notes) {
        if (groups.empty() || note.start - endOf(groups.back().back()) >= kPhraseGapSeconds) {
            groups.emplace_back();
        }
        groups.back().push_back(std::move(note));
    }

    std::vector<TimedPhrase> phrases;
    for (std::vector<SungNote>& group : groups) {
        const double start = std::max(0.0, group.front().start - kLeadInSeconds);
        const double end = endOf(group.back());
        for (SungNote& note : group) {
            note.start -= start;
        }
        Phrase phrase;
        phrase.notes = std::move(group);
        phrase.length = end + kTailSeconds - start;
        phrases.push_back({.start = start, .phrase = std::move(phrase)});
    }
    for (std::size_t index = 0; index + 1 < phrases.size(); ++index) {
        Phrase& phrase = phrases[index].phrase;
        phrase.length = std::min(phrase.length, phrases[index + 1].start - phrases[index].start);
    }
    return phrases;
}

}  // namespace emerick::vocal
