#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace emerick::vocal {

// The lyric as hiragana when it is hiragana, katakana or a romaji syllable of the standard Japanese set.
[[nodiscard]] std::optional<std::string> hiraganaOf(std::string_view lyric);

// The text with each katakana letter as its hiragana.
[[nodiscard]] std::string asHiragana(std::string_view text);

// The romaji of a hiragana or katakana syllable of the standard Japanese set, in its Hepburn spelling.
[[nodiscard]] std::optional<std::string> romajiOf(std::string_view lyric);

// The syllables of a word in hiragana, kana or romaji, as hiragana; empty when part of it is no Japanese syllable.
[[nodiscard]] std::vector<std::string> syllablesOf(std::string_view word);

// The vowel a syllable ends on, as "a", "i", "u", "e", "o" or "n", read from its last kana or romaji letter.
[[nodiscard]] std::optional<std::string> vowelOf(std::string_view syllable);

// The hiragana that sings a vowel vowelOf returns on its own.
[[nodiscard]] std::string vowelKana(std::string_view vowel);

}  // namespace emerick::vocal
