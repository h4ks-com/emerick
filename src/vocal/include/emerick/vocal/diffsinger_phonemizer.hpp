#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "emerick/vocal/diffsinger_dictionary.hpp"
#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

class CmuDict;

// A model's phoneme ids, from its phonemes.json.
using PhonemeTokens = std::unordered_map<std::string, std::int64_t>;

// What turns lyrics into phonemes: the dictionary of one language, the duration model's phonemes and the language
// code that prefixes phonemes a user spells without it ("aa" for "en/aa"), and the English dictionary for the words
// the language's own dictionary lacks.
struct Lexicon {
    const PhonemeDictionary* dictionary = nullptr;
    const PhonemeTokens* tokens = nullptr;
    std::string language;
    const CmuDict* cmudict = nullptr;
};

// Phonemes sung from start on at one MIDI pitch, the unit the duration model aligns its durations to.
struct PhonemeGroup {
    double start = 0.0;
    int pitch = 60;
    std::vector<std::string> phonemes;

    bool operator==(const PhonemeGroup&) const = default;
};

// The groups of a run of notes without a gap: an SP before the first note holding the first word's leading
// consonants, a group per note that starts a vowel, and an empty group at the end of the last note.
using Sentence = std::vector<PhonemeGroup>;

// Seconds of SP before the first note of a sentence, where its leading consonants go.
inline constexpr double kSentencePadding = 0.5;

// A lyric that holds the vowel of the note before: "+~", "+*" or "-".
[[nodiscard]] bool holdsVowel(const std::string& lyric);

// The phonemes of a word and, when they are a guess, a line saying how it was read, such as "Streetlights spelled as
// street + lights".
struct SungWord {
    std::vector<std::string> phonemes;
    std::string notice;
};

// The phonemes of the word that starts at note: its spelled phonemes, else the dictionary entry of its lyric or of
// its lyric in lower case, else the lyric as one phoneme, else for kanji, kana or Chinese characters the dictionary
// entry of each syllable they read as, kana by mora and Chinese as pinyin, else its English reading: the CMUdict
// pronunciation, each
// part of a hyphenated word, then a guess from a CMUdict stem and suffix, two CMUdict words joined, or its spelling,
// each only when the voice sings all its phonemes. Throws SingError naming what the voice does not know.
[[nodiscard]] SungWord sungWord(const SungNote& note, const Lexicon& lexicon);

// Splits a word's phonemes at each vowel, or at the glide of a consonant-glide-vowel syllable, into the phonemes
// before its first note and those of each of its noteCount notes; extra vowels stay on the last note.
[[nodiscard]] std::vector<std::vector<std::string>> splitWord(const std::vector<std::string>& phonemes,
                                                              std::size_t noteCount,
                                                              const PhonemeDictionary& dictionary);

// The sentences of notes, which must be sorted and must not overlap. Each guessed word adds its notice to notices.
// Chinese characters on consecutive words read together, so a character reads with the phrase its neighbours form.
[[nodiscard]] std::vector<Sentence> sentencesOf(const std::vector<SungNote>& notes, const Lexicon& lexicon,
                                                std::vector<std::string>* notices = nullptr);

}  // namespace emerick::vocal
