#include "emerick/vocal/editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <map>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "emerick/core/join.hpp"
#include "emerick/core/words.hpp"
#include "emerick/vocal/readings.hpp"

namespace emerick::vocal {

namespace {

constexpr double kCentsPerSemitone = 100.0;

const model::Note* noteUnder(const std::vector<model::Note>& notes, const PathPoint& point) {
    const model::Note* found = nullptr;
    for (const model::Note& note : notes) {
        if (point.tick >= note.start && point.tick < note.start + note.length &&
            (found == nullptr || std::abs(note.pitch - point.note) < std::abs(found->pitch - point.note))) {
            found = &note;
        }
    }
    return found;
}

}  // namespace

std::vector<PitchPoint> pathOffset(const std::vector<PathPoint>& path, const std::vector<model::Note>& notes) {
    std::map<core::Ticks, double> cents;
    for (const PathPoint& point : path) {
        if (const model::Note* note = noteUnder(notes, point)) {
            cents.insert_or_assign(point.tick, std::clamp((point.note - note->pitch) * kCentsPerSemitone,
                                                          -kMaxPitchCents, kMaxPitchCents));
        }
    }
    return cents | std::views::transform([](const auto& entry) {
               return PitchPoint{.tick = entry.first, .cents = entry.second};
           }) |
           std::ranges::to<std::vector>();
}

std::vector<PitchPoint> mergePitchPoints(const std::vector<PitchPoint>& existing,
                                         const std::vector<PitchPoint>& drawn) {
    if (drawn.empty()) {
        return existing;
    }
    const core::Ticks from = drawn.front().tick;
    const core::Ticks to = drawn.back().tick;
    std::vector<PitchPoint> merged;
    std::ranges::copy_if(existing, std::back_inserter(merged),
                         [&](const PitchPoint& point) { return point.tick < from - 1; });
    if (from > 0) {
        merged.push_back({.tick = from - 1, .cents = centsAt(existing, from - 1)});
    }
    std::ranges::copy(drawn, std::back_inserter(merged));
    merged.push_back({.tick = to + 1, .cents = centsAt(existing, to + 1)});
    std::ranges::copy_if(existing, std::back_inserter(merged),
                         [&](const PitchPoint& point) { return point.tick > to + 1; });
    if (std::ranges::all_of(merged, [](const PitchPoint& point) { return point.cents == 0.0; })) {
        return {};
    }
    return merged;
}

std::vector<PitchPoint> erasePitchPoints(const std::vector<PitchPoint>& existing, core::Ticks from, core::Ticks to) {
    const auto [low, high] = std::minmax(from, to);
    return mergePitchPoints(
        existing, low == high ? std::vector<PitchPoint>{{.tick = low, .cents = 0.0}}
                              : std::vector<PitchPoint>{{.tick = low, .cents = 0.0}, {.tick = high, .cents = 0.0}});
}

namespace {

// The words of text, each parted by whitespace except a bracketed group of phonemes, which stays whole.
std::vector<std::string> wordsOf(std::string_view text) {
    const auto words = core::words(text) | std::ranges::to<std::vector<std::string_view>>();
    const auto closes = [](std::string_view word) { return word.contains(']'); };
    std::vector<std::string> found;
    for (auto word = words.begin(); word != words.end();) {
        auto last = word;
        if (word->starts_with('[') && !closes(*word)) {
            if (const auto closing = std::find_if(word + 1, words.end(), closes); closing != words.end()) {
                last = closing;
            }
        }
        found.push_back(core::join(std::ranges::subrange(word, last + 1), " "));
        word = last + 1;
    }
    return found;
}

}  // namespace

std::vector<std::string> lyricsOf(std::string_view text, std::string_view language) {
    std::vector<std::string> lyrics;
    for (const std::string& word : wordsOf(text)) {
        if (continuesWord(word) || !spelledPhonemes(word).empty()) {
            lyrics.push_back(word);
            continue;
        }
        const std::string letters = withoutSymbols(word);
        if (!word.contains('-') && language == "zh" && allHan(letters)) {
            std::ranges::move(lettersOf(letters), std::back_inserter(lyrics));
            continue;
        }
        if (!word.contains('-') && (hasKana(letters) || (language == "ja" && hasHan(letters)))) {
            // The singers split a word at its vowels, so we give っ no note of its own.
            const auto notes =
                std::ranges::count_if(japaneseSyllables(letters), [](const std::string& mora) { return mora != "っ"; });
            lyrics.push_back(word);
            lyrics.insert(lyrics.end(), notes > 1 ? static_cast<std::size_t>(notes - 1) : 0, "+");
            continue;
        }
        const std::vector<std::string> syllables =
            word | std::views::split('-') | std::views::filter([](const auto& part) { return !part.empty(); }) |
            std::views::transform([](const auto& part) { return std::string(part.begin(), part.end()); }) |
            std::ranges::to<std::vector>();
        if (syllables.empty()) {
            continue;
        }
        lyrics.push_back(syllables | std::views::join | std::ranges::to<std::string>());
        lyrics.insert(lyrics.end(), syllables.size() - 1, "+");
    }
    return lyrics;
}

std::vector<model::Note> notesInSingingOrder(std::vector<model::Note> notes) {
    std::ranges::stable_sort(notes, [](const model::Note& left, const model::Note& right) {
        return std::pair{left.start, -left.pitch} < std::pair{right.start, -right.pitch};
    });
    return notes;
}

}  // namespace emerick::vocal
