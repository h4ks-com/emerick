#include "emerick/vocal/diffsinger_phonemizer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

#include "cmudict.hpp"
#include "emerick/core/fuzzy.hpp"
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
    const auto& words = lexicon.dictionary->words;
    auto found = words.find(note.lyric);
    if (found == words.end()) {
        found = words.find(core::toLower(note.lyric));
    }
    if (found == words.end()) {
        if (const std::optional<std::string> romaji = romajiOf(note.lyric)) {
            found = words.find(*romaji);
        }
    }
    if (found != words.end() && !found->second.empty()) {
        const auto unsung = std::ranges::find_if(
            found->second, [&](const std::string& phoneme) { return !lexicon.tokens->contains(phoneme); });
        if (unsung != found->second.end()) {
            throw SingError("the voice cannot sing the phoneme \"" + *unsung + "\" of the word \"" + note.lyric + "\"");
        }
        return {.phonemes = found->second, .notice = {}};
    }
    if (const std::optional<std::string> phoneme = knownPhoneme(note.lyric, lexicon)) {
        return {.phonemes = {*phoneme}, .notice = {}};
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
    for (const std::vector<std::size_t>& word : wordsOf(notes)) {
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
        SungWord spoken = sungWord(first, lexicon);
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
