#include "english_guess.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iterator>
#include <ranges>
#include <utility>

#include "emerick/core/fuzzy.hpp"
#include "emerick/core/words.hpp"

namespace emerick::vocal {

namespace {

using Phonemes = std::vector<std::string>;

struct Found {
    Phonemes phonemes;
    std::vector<std::string> pieces;
};

bool isLetter(char letter) { return letter >= 'a' && letter <= 'z'; }

bool isVowelLetter(char letter) { return std::string_view("aeiou").contains(letter); }

bool endsIn(const Phonemes& phonemes, std::initializer_list<std::string_view> sounds) {
    return !phonemes.empty() && std::ranges::contains(sounds, phonemes.back());
}

bool endsSibilant(const Phonemes& stem) { return endsIn(stem, {"s", "z", "sh", "zh", "ch", "jh"}); }

bool endsVoiceless(const Phonemes& stem) { return endsIn(stem, {"p", "t", "k", "f", "th", "s", "sh", "ch", "hh"}); }

Phonemes ingSound([[maybe_unused]] const Phonemes& stem) { return {"ih", "ng"}; }

Phonemes droppedGSound([[maybe_unused]] const Phonemes& stem) { return {"ih", "n"}; }

Phonemes pluralSound(const Phonemes& stem) {
    if (endsSibilant(stem)) {
        return {"ih", "z"};
    }
    return {endsVoiceless(stem) ? "s" : "z"};
}

Phonemes sibilantPluralSound(const Phonemes& stem) { return endsSibilant(stem) ? pluralSound(stem) : Phonemes{}; }

Phonemes pastSound(const Phonemes& stem) {
    if (endsIn(stem, {"t", "d"})) {
        return {"ih", "d"};
    }
    return {endsVoiceless(stem) ? "t" : "d"};
}

Phonemes lySound([[maybe_unused]] const Phonemes& stem) { return {"l", "iy"}; }

Phonemes erSound([[maybe_unused]] const Phonemes& stem) { return {"er"}; }

Phonemes estSound([[maybe_unused]] const Phonemes& stem) { return {"ah", "s", "t"}; }

struct Suffix {
    std::string_view ending;
    Phonemes (*sound)(const Phonemes& stem);
    bool reshapesStem;
};

constexpr std::array<Suffix, 9> kSuffixes{{
    {"in'", droppedGSound, true},
    {"'s", pluralSound, false},
    {"ing", ingSound, true},
    {"est", estSound, true},
    {"ed", pastSound, true},
    {"es", sibilantPluralSound, false},
    {"ly", lySound, false},
    {"er", erSound, true},
    {"s", pluralSound, false},
}};

constexpr std::size_t kShortestPart = 3;
constexpr std::size_t kShortestStem = 2;

bool endsDoubledConsonant(std::string_view stem) {
    return stem.size() >= 2 && stem.back() == stem[stem.size() - 2] && !isVowelLetter(stem.back());
}

bool endsVowelAndConsonant(std::string_view stem) {
    return stem.size() >= 2 && !isVowelLetter(stem.back()) && isVowelLetter(stem[stem.size() - 2]);
}

std::vector<std::string> stemSpellings(std::string_view stem, bool reshapes) {
    const std::string plain{stem};
    if (!reshapes) {
        return {plain};
    }
    const std::string withE = plain + "e";
    std::vector<std::string> spellings{plain, withE};
    if (endsDoubledConsonant(stem)) {
        spellings = {plain, plain.substr(0, plain.size() - 1), withE};
    } else if (endsVowelAndConsonant(stem)) {
        spellings = {withE, plain};
    }
    if (stem.ends_with('i')) {
        spellings.push_back(plain.substr(0, plain.size() - 1) + "y");
    }
    return spellings;
}

std::vector<Found> inflections(const CmuDict& dictionary, std::string_view word, std::size_t shortestStem) {
    std::vector<Found> found;
    for (const Suffix& suffix : kSuffixes) {
        if (word.size() <= suffix.ending.size() || !word.ends_with(suffix.ending)) {
            continue;
        }
        const std::string_view stem = word.substr(0, word.size() - suffix.ending.size());
        for (const std::string& spelling : stemSpellings(stem, suffix.reshapesStem)) {
            const std::optional<Phonemes> known =
                spelling.size() < shortestStem ? std::nullopt : dictionary.find(spelling);
            if (!known) {
                continue;
            }
            Phonemes ending = suffix.sound(*known);
            if (!ending.empty()) {
                Phonemes phonemes = *known;
                phonemes.insert(phonemes.end(), ending.begin(), ending.end());
                found.push_back({.phonemes = std::move(phonemes), .pieces = {spelling, std::string{suffix.ending}}});
            }
        }
    }
    return found;
}

std::vector<Found> readings(const CmuDict& dictionary, std::string_view word, bool withSuffixes) {
    std::vector<Found> found;
    if (const std::optional<Phonemes> known = dictionary.find(word)) {
        found.push_back({.phonemes = *known, .pieces = {std::string{word}}});
    }
    if (withSuffixes) {
        std::ranges::move(inflections(dictionary, word, kShortestPart), std::back_inserter(found));
    }
    return found;
}

std::string joined(const std::vector<std::string>& pieces) {
    std::string text;
    for (const std::string& piece : pieces) {
        text += (text.empty() ? "" : " + ") + piece;
    }
    return text;
}

std::optional<GuessedWord> singableGuess(Found found, const Singable& singable) {
    if (!singable(found.phonemes)) {
        return std::nullopt;
    }
    return GuessedWord{.phonemes = std::move(found.phonemes), .how = "spelled as " + joined(found.pieces)};
}

std::optional<GuessedWord> stemAndSuffix(const CmuDict& dictionary, std::string_view word, const Singable& singable) {
    for (Found& found : inflections(dictionary, word, kShortestStem)) {
        if (std::optional<GuessedWord> guess = singableGuess(std::move(found), singable)) {
            return guess;
        }
    }
    return std::nullopt;
}

std::optional<GuessedWord> joinedWords(const CmuDict& dictionary, std::string_view word, const Singable& singable) {
    if (word.size() < 2 * kShortestPart) {
        return std::nullopt;
    }
    for (const bool withSuffixes : {false, true}) {
        for (std::size_t cut = word.size() - kShortestPart; cut >= kShortestPart; --cut) {
            const std::vector<Found> firsts = readings(dictionary, word.substr(0, cut), withSuffixes);
            const std::vector<Found> seconds = readings(dictionary, word.substr(cut), withSuffixes);
            for (const Found& first : firsts) {
                for (const Found& second : seconds) {
                    Found both = first;
                    both.phonemes.insert(both.phonemes.end(), second.phonemes.begin(), second.phonemes.end());
                    both.pieces.insert(both.pieces.end(), second.pieces.begin(), second.pieces.end());
                    if (std::optional<GuessedWord> guess = singableGuess(std::move(both), singable)) {
                        return guess;
                    }
                }
            }
        }
    }
    return std::nullopt;
}

constexpr std::array<std::pair<std::string_view, std::string_view>, 20> kLetterGroups{{
    {"tion", "sh ah n"}, {"igh", "ay"}, {"sh", "sh"}, {"ch", "ch"}, {"th", "th"},   {"ng", "ng"},   {"ph", "f"},
    {"ck", "k"},         {"qu", "k w"}, {"ee", "iy"}, {"ea", "iy"}, {"oo", "uw"},   {"ou", "aw"},   {"ow", "ow"},
    {"ai", "ey"},        {"ay", "ey"},  {"oa", "ow"}, {"er", "er"}, {"ar", "aa r"}, {"or", "ao r"},
}};

constexpr std::array<std::string_view, 26> kLetters{"ae", "b", "k",  "d", "eh", "f",   "g", "hh", "ih",
                                                    "jh", "k", "l",  "m", "n",  "aa",  "p", "k",  "r",
                                                    "s",  "t", "ah", "v", "w",  "k s", "y", "z"};

std::string withoutSilentE(std::string letters) {
    const std::size_t size = letters.size();
    const bool silent = size > 2 && letters.back() == 'e' && !isVowelLetter(letters[size - 2]) &&
                        std::ranges::any_of(letters.substr(0, size - 1), isVowelLetter);
    if (silent) {
        letters.pop_back();
    }
    return letters;
}

void append(Phonemes& phonemes, std::string_view sounds) {
    for (const std::string_view sound : core::words(sounds)) {
        phonemes.emplace_back(sound);
    }
}

Phonemes spelledPhonemes(std::string_view word) {
    const std::string letters = withoutSilentE(word | std::views::filter(isLetter) | std::ranges::to<std::string>());
    Phonemes phonemes;
    for (std::size_t at = 0; at < letters.size();) {
        const std::string_view rest = std::string_view(letters).substr(at);
        const auto* const group =
            std::ranges::find_if(kLetterGroups, [&](const auto& entry) { return rest.starts_with(entry.first); });
        if (group != kLetterGroups.end()) {
            append(phonemes, group->second);
            at += group->first.size();
            continue;
        }
        const char letter = rest.front();
        const bool doubled = rest.size() > 1 && rest[1] == letter && !isVowelLetter(letter);
        const bool endingY = letter == 'y' && rest.size() == 1 && at > 0 && !isVowelLetter(letters[at - 1]);
        append(phonemes, endingY ? "iy" : kLetters[static_cast<std::size_t>(letter - 'a')]);
        at += doubled ? 2 : 1;
    }
    return phonemes;
}

std::optional<GuessedWord> fromSpelling(std::string_view word, const Singable& singable) {
    Phonemes phonemes = spelledPhonemes(word);
    if (phonemes.empty() || !singable(phonemes)) {
        return std::nullopt;
    }
    return GuessedWord{.phonemes = std::move(phonemes), .how = "guessed from spelling"};
}

bool isAsciiLetter(char letter) { return isLetter(letter) || (letter >= 'A' && letter <= 'Z'); }

std::size_t utf8Size(char lead) {
    const auto byte = static_cast<unsigned char>(lead);
    if (byte >= 0xF0) {
        return 4;
    }
    if (byte >= 0xE0) {
        return 3;
    }
    return byte >= 0xC0 ? 2 : 1;
}

constexpr std::array<std::string_view, 3> kApostrophes{"’", "‘", "ʼ"};

constexpr std::array<std::pair<std::string_view, char>, 16> kAccents{{
    {"àáâãäå", 'a'},
    {"ÀÁÂÃÄÅ", 'A'},
    {"ç", 'c'},
    {"Ç", 'C'},
    {"èéêë", 'e'},
    {"ÈÉÊË", 'E'},
    {"ìíîï", 'i'},
    {"ÌÍÎÏ", 'I'},
    {"ñ", 'n'},
    {"Ñ", 'N'},
    {"òóôõö", 'o'},
    {"ÒÓÔÕÖ", 'O'},
    {"ùúûü", 'u'},
    {"ÙÚÛÜ", 'U'},
    {"ýÿ", 'y'},
    {"Ý", 'Y'},
}};

}  // namespace

std::string plainEnglish(std::string_view text) {
    std::string plain;
    while (!text.empty()) {
        const auto* const apostrophe =
            std::ranges::find_if(kApostrophes, [&](std::string_view mark) { return text.starts_with(mark); });
        if (apostrophe != kApostrophes.end()) {
            plain += '\'';
            text.remove_prefix(apostrophe->size());
            continue;
        }
        const std::string_view letter = text.substr(0, std::min(utf8Size(text.front()), text.size()));
        const auto* const accent = std::ranges::find_if(
            kAccents, [&](const auto& group) { return letter.size() > 1 && group.first.contains(letter); });
        if (accent != kAccents.end()) {
            plain += accent->second;
        } else {
            plain += letter;
        }
        text.remove_prefix(letter.size());
    }
    return plain;
}

std::string trimmedWord(std::string_view text) {
    const auto* const first = std::ranges::find_if(text, isAsciiLetter);
    const auto last =
        std::ranges::find_if(text | std::views::reverse, [](char c) { return isAsciiLetter(c) || c == '\''; });
    std::string word = first < last.base() ? std::string(first, last.base()) : std::string{};
    if (word.ends_with('\'') && !core::toLower(word).ends_with("in'")) {
        word.pop_back();
    }
    return word;
}

std::optional<GuessedWord> guessWord(const CmuDict& dictionary, std::string_view word, const Singable& singable) {
    const std::string kept = trimmedWord(word);
    if (kept.empty()) {
        return std::nullopt;
    }
    const std::string letters = kept | std::views::filter(isLetter) | std::ranges::to<std::string>();
    if (std::optional<GuessedWord> guess = stemAndSuffix(dictionary, kept, singable)) {
        return guess;
    }
    if (std::optional<GuessedWord> guess = joinedWords(dictionary, letters, singable)) {
        return guess;
    }
    return fromSpelling(letters, singable);
}

}  // namespace emerick::vocal
