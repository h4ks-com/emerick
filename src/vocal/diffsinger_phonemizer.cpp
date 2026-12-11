#include "emerick/vocal/diffsinger_phonemizer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "cmudict.hpp"
#include "emerick/core/fuzzy.hpp"
#include "emerick/core/join.hpp"
#include "emerick/vocal/readings.hpp"
#include "english_guess.hpp"
#include "kana.hpp"

namespace emerick::vocal {

namespace {

constexpr double kTouching = 1e-6;

std::optional<std::string> knownPhoneme(const std::string& phoneme, const Lexicon& lexicon) {
    const auto sings = [&](const std::string& symbol) {
        return lexicon.dictionary->knows(symbol) && lexicon.tokens->contains(symbol);
    };
    if (sings(phoneme)) {
        return phoneme;
    }
    if (!lexicon.language.empty() && sings(lexicon.language + "/" + phoneme)) {
        return lexicon.language + "/" + phoneme;
    }
    return std::nullopt;
}

constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kCloseEquivalents{{
    {"ah", "ax"},
    {"ax", "ah"},
    {"dx", "d"},
}};

std::string dictionaryWord(const std::string& lyric) {
    const auto inWord = [](char letter) { return letter >= 'a' && letter <= 'z'; };
    const std::string lower = core::toLower(lyric);
    const auto first = std::ranges::find_if(lower, inWord);
    const auto last = std::ranges::find_if(lower | std::views::reverse, inWord).base();
    return first < last ? std::string(first, last) : std::string{};
}

std::optional<std::string> voicePhoneme(const std::string& phoneme, const Lexicon& lexicon) {
    std::optional<std::string> known = knownPhoneme(phoneme, lexicon);
    for (const auto& [name, equivalent] : kCloseEquivalents) {
        if (!known && name == phoneme) {
            known = knownPhoneme(std::string{equivalent}, lexicon);
        }
    }
    return known;
}

std::optional<std::vector<std::string>> voicePhonemes(const std::vector<std::string>& arpabet, const Lexicon& lexicon) {
    std::vector<std::string> sung;
    for (const std::string& phoneme : arpabet) {
        std::optional<std::string> known = voicePhoneme(phoneme, lexicon);
        if (!known) {
            return std::nullopt;
        }
        sung.push_back(*std::move(known));
    }
    return sung;
}

std::optional<std::vector<std::string>> dictionaryEntry(const std::string& word, const Lexicon& lexicon) {
    if (lexicon.cmudict == nullptr) {
        return std::nullopt;
    }
    std::optional<std::vector<std::string>> arpabet = lexicon.cmudict->find(core::toLower(word));
    if (!arpabet) {
        arpabet = lexicon.cmudict->find(dictionaryWord(word));
    }
    return arpabet;
}

std::string unsungPhoneme(const std::vector<std::string>& entry, const Lexicon& lexicon) {
    const auto unsung = std::ranges::find_if(
        entry, [&](const std::string& phoneme) { return !voicePhoneme(phoneme, lexicon).has_value(); });
    return unsung == entry.end() ? std::string{} : *unsung;
}

std::optional<SungWord> guessedWord(const std::string& word, const Lexicon& lexicon, const std::string& lacking) {
    const Singable singable = [&](const std::vector<std::string>& arpabet) {
        return voicePhonemes(arpabet, lexicon).has_value();
    };
    const std::optional<GuessedWord> guess = guessWord(*lexicon.cmudict, core::toLower(word), singable);
    if (!guess) {
        return std::nullopt;
    }
    std::optional<std::vector<std::string>> sung = voicePhonemes(guess->phonemes, lexicon);
    if (!sung) {
        return std::nullopt;
    }
    const std::string opening = lacking.empty() ? " " : ": the voice lacks " + lacking + ", ";
    return SungWord{.phonemes = *std::move(sung), .notice = trimmedWord(word) + opening + guess->how};
}

std::optional<SungWord> englishWord(const std::string& word, const Lexicon& lexicon);

std::optional<SungWord> hyphenatedWord(const std::string& word, const Lexicon& lexicon) {
    if (!word.contains('-')) {
        return std::nullopt;
    }
    SungWord whole;
    std::size_t count = 0;
    for (const auto part : word | std::views::split('-')) {
        const std::string text(part.begin(), part.end());
        if (trimmedWord(text).empty()) {
            continue;
        }
        std::optional<SungWord> sung = englishWord(text, lexicon);
        if (!sung) {
            return std::nullopt;
        }
        whole.phonemes.insert(whole.phonemes.end(), sung->phonemes.begin(), sung->phonemes.end());
        if (!sung->notice.empty()) {
            whole.notice += (whole.notice.empty() ? "" : "; ") + sung->notice;
        }
        ++count;
    }
    return count > 1 ? std::optional<SungWord>(std::move(whole)) : std::nullopt;
}

std::optional<SungWord> englishWord(const std::string& word, const Lexicon& lexicon) {
    if (lexicon.cmudict == nullptr) {
        return std::nullopt;
    }
    std::string lacking;
    if (const std::optional<std::vector<std::string>> entry = dictionaryEntry(word, lexicon)) {
        if (std::optional<std::vector<std::string>> sung = voicePhonemes(*entry, lexicon)) {
            return SungWord{.phonemes = *std::move(sung), .notice = {}};
        }
        lacking = unsungPhoneme(*entry, lexicon);
    }
    if (std::optional<SungWord> parts = hyphenatedWord(word, lexicon)) {
        return parts;
    }
    return guessedWord(word, lexicon, lacking);
}

[[noreturn]] void refuseUnsungEntry(const std::vector<std::string>& entry, const std::string& word,
                                    const Lexicon& lexicon) {
    throw SingError("the voice cannot sing the phoneme \"" + unsungPhoneme(entry, lexicon) + "\" of the word \"" +
                    word + "\"");
}

std::string languageName(const Lexicon& lexicon) {
    return lexicon.language.empty() ? std::string{"its"} : "its " + lexicon.language;
}

// A lyric in Japanese or Chinese letters as the syllables the dictionary spells, and the notice that says how it was
// read when the letters allow more than one reading.
struct Reading {
    std::vector<std::string> syllables;
    std::string notice;
};

using DictionaryEntry = std::unordered_map<std::string, std::vector<std::string>>::const_iterator;

std::optional<DictionaryEntry> entryOf(const std::string& lyric, const Lexicon& lexicon) {
    const auto& words = lexicon.dictionary->words;
    auto found = words.find(lyric);
    if (found == words.end()) {
        found = words.find(core::toLower(lyric));
    }
    if (found == words.end()) {
        if (const std::optional<std::string> romaji = romajiOf(lyric)) {
            found = words.find(*romaji);
        }
    }
    return found == words.end() || found->second.empty() ? std::nullopt : std::optional(found);
}

bool spelledDirectly(const std::string& lyric, const Lexicon& lexicon) {
    return entryOf(lyric, lexicon).has_value() || knownPhoneme(lyric, lexicon).has_value();
}

// Japanese dictionaries spell many pinyin syllables too, so we tell them apart by a syllable only Japanese has.
bool spellsJapanese(const Lexicon& lexicon) {
    return lexicon.dictionary->words.contains("tsu") || lexicon.dictionary->words.contains("つ");
}

bool readsAsChinese(const std::string& lyric, const Lexicon& lexicon) {
    if (!allHan(lyric) || lexicon.language == "ja") {
        return false;
    }
    return lexicon.language == "zh" ||
           (!spellsJapanese(lexicon) && std::ranges::all_of(pinyinOf(lyric), [&](const std::string& syllable) {
               return lexicon.dictionary->words.contains(syllable);
           }));
}

// The readings of the lyrics that start words, with their punctuation left out: Japanese words alone, and runs of
// Chinese words together so each character reads with the phrase it forms with the characters of the words around it.
// A Chinese word gets a notice when its phrase reads a character other than the character alone.
std::vector<std::optional<Reading>> readingsOf(const std::vector<std::string>& written, const Lexicon& lexicon) {
    const std::vector<std::string> lyrics =
        written | std::views::transform([](const std::string& lyric) { return withoutSymbols(lyric); }) |
        std::ranges::to<std::vector>();
    std::vector<std::optional<Reading>> readings(lyrics.size());
    std::vector<std::size_t> run;
    const auto readRun = [&] {
        const std::vector<std::string> syllables = pinyinOf(
            run | std::views::transform([&](std::size_t index) -> const std::string& { return lyrics[index]; }) |
            std::views::join | std::ranges::to<std::string>());
        std::size_t at = 0;
        for (const std::size_t index : run) {
            const std::vector<std::string> letters = lettersOf(lyrics[index]);
            Reading reading{.syllables = {syllables.begin() + static_cast<std::ptrdiff_t>(at),
                                          syllables.begin() + static_cast<std::ptrdiff_t>(at + letters.size())},
                            .notice = {}};
            at += letters.size();
            const auto alone = [](const std::string& letter) { return pinyinOf(letter).front(); };
            if (!std::ranges::equal(reading.syllables, letters | std::views::transform(alone))) {
                reading.notice = lyrics[index] + " read as " + core::join(reading.syllables, " ");
            }
            readings[index] = std::move(reading);
        }
        run.clear();
    };
    for (std::size_t index = 0; index < lyrics.size(); ++index) {
        const std::string& lyric = lyrics[index];
        if (lyric.empty() || (!hasHan(lyric) && !hasKana(lyric)) || spelledDirectly(written[index], lexicon)) {
            readRun();
            continue;
        }
        if (readsAsChinese(lyric, lexicon)) {
            run.push_back(index);
            continue;
        }
        readRun();
        std::vector<std::string> syllables = japaneseSyllables(lyric);
        if (!syllables.empty()) {
            const std::string notice = hasHan(lyric) ? lyric + " read as " + core::join(syllables, "") : std::string{};
            readings[index] = Reading{.syllables = std::move(syllables), .notice = notice};
        }
    }
    readRun();
    return readings;
}

std::vector<std::string> syllablePhonemes(const std::string& syllable, const std::string& lyric,
                                          const Lexicon& lexicon) {
    std::optional<DictionaryEntry> entry = entryOf(syllable, lexicon);
    if (!entry && syllable == "っ") {
        entry = entryOf("cl", lexicon);
    }
    if (!entry) {
        throw SingError("\"" + lyric + "\" reads as the syllable \"" + syllable + "\", which is not in " +
                        languageName(lexicon) + " dictionary");
    }
    const std::vector<std::string>& phonemes = (*entry)->second;
    const auto unsung =
        std::ranges::find_if(phonemes, [&](const std::string& phoneme) { return !lexicon.tokens->contains(phoneme); });
    if (unsung != phonemes.end()) {
        throw SingError("the voice cannot sing the phoneme \"" + *unsung + "\" of the word \"" + lyric + "\"");
    }
    return phonemes;
}

SungWord readWord(const Reading& reading, const std::string& lyric, const Lexicon& lexicon) {
    SungWord word{.phonemes = {}, .notice = reading.notice};
    for (const std::string& syllable : reading.syllables) {
        const std::vector<std::string> phonemes = syllablePhonemes(syllable, lyric, lexicon);
        word.phonemes.insert(word.phonemes.end(), phonemes.begin(), phonemes.end());
    }
    return word;
}

SungWord sungWordAs(const SungNote& note, const Lexicon& lexicon, const std::optional<Reading>& reading) {
    if (!note.phonemes.empty()) {
        return {.phonemes = note.phonemes | std::views::transform([&](const std::string& phoneme) {
                                if (std::optional<std::string> known = knownPhoneme(phoneme, lexicon)) {
                                    return *std::move(known);
                                }
                                throw SingError("the voice has no phoneme \"" + phoneme + "\"");
                            }) |
                            std::ranges::to<std::vector>(),
                .notice = {}};
    }
    if (const std::optional<DictionaryEntry> found = entryOf(note.lyric, lexicon)) {
        const auto unsung = std::ranges::find_if(
            (*found)->second, [&](const std::string& phoneme) { return !lexicon.tokens->contains(phoneme); });
        if (unsung != (*found)->second.end()) {
            throw SingError("the voice cannot sing the phoneme \"" + *unsung + "\" of the word \"" + note.lyric + "\"");
        }
        return {.phonemes = (*found)->second, .notice = {}};
    }
    if (const std::optional<std::string> phoneme = knownPhoneme(note.lyric, lexicon)) {
        return {.phonemes = {*phoneme}, .notice = {}};
    }
    if (reading) {
        return readWord(*reading, note.lyric, lexicon);
    }
    const std::string word = plainEnglish(note.lyric);
    if (std::optional<SungWord> english = englishWord(word, lexicon)) {
        return *std::move(english);
    }
    if (const std::optional<std::vector<std::string>> entry = dictionaryEntry(word, lexicon)) {
        refuseUnsungEntry(*entry, note.lyric, lexicon);
    }
    throw SingError("the word \"" + note.lyric + "\" is not in " + languageName(lexicon) +
                    " dictionary; spell its phonemes in brackets on the note, such as [hh ow l d]");
}

// The indexes of notes, split into words: each word starts at a note whose lyric does not continue the one before.
std::vector<std::vector<std::size_t>> wordsOf(const std::vector<SungNote>& notes) {
    std::vector<std::vector<std::size_t>> words;
    for (std::size_t index = 0; index < notes.size(); ++index) {
        if (!continuesWord(notes[index].lyric)) {
            words.emplace_back();
        } else if (words.empty()) {
            throw SingError("the first note's lyric \"" + notes[index].lyric + "\" continues no word");
        }
        words.back().push_back(index);
    }
    return words;
}

}  // namespace

bool holdsVowel(const std::string& lyric) { return lyric.starts_with("+~") || lyric.starts_with("+*") || lyric == "-"; }

SungWord sungWord(const SungNote& note, const Lexicon& lexicon) {
    return sungWordAs(note, lexicon, note.phonemes.empty() ? readingsOf({note.lyric}, lexicon).front() : std::nullopt);
}

std::vector<std::vector<std::string>> splitWord(const std::vector<std::string>& phonemes, std::size_t noteCount,
                                                const PhonemeDictionary& dictionary) {
    std::vector<bool> starts(phonemes.size(), false);
    if (std::ranges::none_of(phonemes, [&](const std::string& phoneme) { return dictionary.isVowel(phoneme); }) &&
        !starts.empty()) {
        starts.front() = true;
    }
    for (std::size_t index = 0; index < phonemes.size(); ++index) {
        if (!dictionary.isVowel(phonemes[index])) {
            continue;
        }
        const bool glideOpens =
            index >= 2 && dictionary.isGlide(phonemes[index - 1]) && !dictionary.isVowel(phonemes[index - 2]);
        starts[glideOpens ? index - 1 : index] = true;
    }
    std::vector<std::vector<std::string>> parts(1);
    for (std::size_t index = 0; index < phonemes.size(); ++index) {
        if (starts[index] && parts.size() <= noteCount) {
            parts.emplace_back();
        }
        parts.back().push_back(phonemes[index]);
    }
    return parts;
}

std::vector<Sentence> sentencesOf(const std::vector<SungNote>& notes, const Lexicon& lexicon,
                                  std::vector<std::string>* notices) {
    std::vector<Sentence> sentences;
    double lastEnd = 0.0;
    const std::vector<std::vector<std::size_t>> words = wordsOf(notes);
    const std::vector<std::optional<Reading>> readings =
        readingsOf(words | std::views::transform([&](const std::vector<std::size_t>& word) {
                       const SungNote& first = notes[word.front()];
                       return first.phonemes.empty() ? first.lyric : std::string{};
                   }) | std::ranges::to<std::vector>(),
                   lexicon);
    for (std::size_t wordIndex = 0; wordIndex < words.size(); ++wordIndex) {
        const std::vector<std::size_t>& word = words[wordIndex];
        const SungNote& first = notes[word.front()];
        if (sentences.empty() || std::abs(first.start - lastEnd) > kTouching) {
            if (!sentences.empty()) {
                const SungNote& last = notes[word.front() - 1];
                sentences.back().push_back({.start = lastEnd, .pitch = last.pitch, .phonemes = {}});
            }
            sentences.push_back({{.start = first.start - kSentencePadding, .pitch = first.pitch, .phonemes = {"SP"}}});
        }
        const auto sung = word | std::views::filter([&](std::size_t index) {
                              return index == word.front() || !holdsVowel(notes[index].lyric);
                          }) |
                          std::ranges::to<std::vector>();
        SungWord spoken = sungWordAs(first, lexicon, readings[wordIndex]);
        if (notices != nullptr && !spoken.notice.empty() && !std::ranges::contains(*notices, spoken.notice)) {
            notices->push_back(std::move(spoken.notice));
        }
        const std::vector<std::vector<std::string>> parts =
            splitWord(spoken.phonemes, sung.size(), *lexicon.dictionary);
        Sentence& sentence = sentences.back();
        sentence.back().phonemes.insert(sentence.back().phonemes.end(), parts.front().begin(), parts.front().end());
        for (std::size_t part = 1; part < parts.size(); ++part) {
            const SungNote& note = notes[sung[part - 1]];
            sentence.push_back({.start = note.start, .pitch = note.pitch, .phonemes = parts[part]});
        }
        const SungNote& last = notes[word.back()];
        lastEnd = last.start + last.length;
    }
    if (!sentences.empty()) {
        sentences.back().push_back({.start = lastEnd, .pitch = notes.back().pitch, .phonemes = {}});
    }
    return sentences;
}

}  // namespace emerick::vocal
