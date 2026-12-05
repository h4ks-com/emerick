#include "emerick/vocal/diffsinger_phonemizer.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <ranges>
#include <utility>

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

std::string lowerCase(std::string text) {
    std::ranges::transform(text, text.begin(), [](char letter) {
        return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
    });
    return text;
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

bool continuesWord(const std::string& lyric) { return lyric.starts_with('+') || lyric == "-"; }

bool holdsVowel(const std::string& lyric) { return lyric.starts_with("+~") || lyric.starts_with("+*") || lyric == "-"; }

std::vector<std::string> wordPhonemes(const SungNote& note, const Lexicon& lexicon) {
    if (!note.phonemes.empty()) {
        return note.phonemes | std::views::transform([&](const std::string& phoneme) {
                   if (std::optional<std::string> known = knownPhoneme(phoneme, lexicon)) {
                       return *std::move(known);
                   }
                   throw SingError("the voice has no phoneme \"" + phoneme + "\"");
               }) |
               std::ranges::to<std::vector>();
    }
    const auto& words = lexicon.dictionary->words;
    auto found = words.find(note.lyric);
    if (found == words.end()) {
        found = words.find(lowerCase(note.lyric));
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
        return found->second;
    }
    if (const std::optional<std::string> phoneme = knownPhoneme(note.lyric, lexicon)) {
        return {*phoneme};
    }
    throw SingError("the word \"" + note.lyric + "\" is not in " + languageName(lexicon) +
                    " dictionary; spell its phonemes on the note");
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

std::vector<Sentence> sentencesOf(const std::vector<SungNote>& notes, const Lexicon& lexicon) {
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
        const std::vector<std::vector<std::string>> parts =
            splitWord(wordPhonemes(first, lexicon), sung.size(), *lexicon.dictionary);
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
