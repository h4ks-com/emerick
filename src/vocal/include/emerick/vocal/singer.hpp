#pragma once

#include <atomic>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/core/words.hpp"
#include "emerick/vocal/expression.hpp"

namespace emerick::vocal {

// Curves of a phrase hold one value per step, from the phrase start.
inline constexpr double kCurveStep = 0.005;

// One note of a phrase, in seconds from the phrase start.
struct SungNote {
    double start = 0.0;
    double length = 0.0;
    int pitch = 60;
    // As written on the note: a syllable or word, "+" for the next syllable of the word and "+~" or "-" to hold the
    // previous vowel.
    std::string lyric;
    // Phonemes the user spelled out, which the singer sings as they are; empty when it reads them from the lyric.
    std::vector<std::string> phonemes;

    bool operator==(const SungNote&) const = default;
};

// A lyric that continues the word of the note before: "+" and its variants, or "-".
[[nodiscard]] inline bool continuesWord(std::string_view lyric) { return lyric.starts_with('+') || lyric == "-"; }

// The phonemes a lyric spells in brackets, such as "[hh ow l d]", or none for any other lyric.
[[nodiscard]] inline std::vector<std::string> spelledPhonemes(std::string_view lyric) {
    if (!lyric.starts_with('[') || !lyric.ends_with(']')) {
        return {};
    }
    return core::words(lyric.substr(1, lyric.size() - 2)) |
           std::views::transform([](std::string_view phoneme) { return std::string{phoneme}; }) |
           std::ranges::to<std::vector>();
}

struct Phrase {
    // Sorted by start, and no two overlap.
    std::vector<SungNote> notes;
    // Seconds to render, from the phrase start; at least the end of the last note.
    double length = 0.0;
    // Cents added to the pitch line the singer would sing, one value per kCurveStep; shorter than the phrase means
    // zero for the rest.
    std::vector<double> pitchOffset;
    // A language code such as "en" or "ja"; empty sings the voice's default.
    std::string language;
    // The speaker of the voice that sings; empty sings its first.
    std::string speaker;
    Expression expression;
    int sampleRate = 44100;

    bool operator==(const Phrase&) const = default;
};

struct PhonemeTiming {
    std::string phoneme;
    double start = 0.0;
    double length = 0.0;

    bool operator==(const PhonemeTiming&) const = default;
};

struct SungPhrase {
    std::vector<float> samples;  // mono, at the phrase's sample rate, from the phrase start
    int sampleRate = 44100;
    // The pitch line the singer sang as fractional MIDI notes, one value per kCurveStep, NaN where nothing sounds.
    std::vector<double> pitch;
    std::vector<PhonemeTiming> phonemes;
    // Words the singer had to guess, such as "zorblax guessed from spelling".
    std::vector<std::string> notices;
};

class SingError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A voice that renders phrases. Any thread, one phrase at a time per singer.
class Singer {
public:
    Singer() = default;
    Singer(const Singer&) = delete;
    Singer& operator=(const Singer&) = delete;
    Singer(Singer&&) = delete;
    Singer& operator=(Singer&&) = delete;
    virtual ~Singer() = default;

    // Returns nothing once stop turns true, which it checks while it works; throws SingError when it cannot sing the
    // phrase.
    [[nodiscard]] virtual std::optional<SungPhrase> sing(const Phrase& phrase, const std::atomic<bool>& stop) = 0;
    // Bumps whenever the same phrase would sound different, so cached renders of an older version render again.
    [[nodiscard]] virtual std::string version() const = 0;
    // The language codes a phrase may ask for, sorted; empty when the voice sings whatever its lyrics spell.
    [[nodiscard]] virtual std::vector<std::string> languages() const { return {}; }
    // The language a phrase with no language sings in; empty when the voice sings whatever its lyrics spell.
    [[nodiscard]] virtual std::string defaultLanguage() const { return {}; }
    // The speaker names a phrase may ask for; empty when the voice has one voice.
    [[nodiscard]] virtual std::vector<std::string> speakers() const { return {}; }
    // The names of the Expression fields the voice takes; a phrase's other fields change nothing.
    [[nodiscard]] virtual std::vector<std::string> expressionFields() const { return {}; }
};

}  // namespace emerick::vocal
