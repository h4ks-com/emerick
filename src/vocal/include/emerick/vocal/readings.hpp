#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace emerick::vocal {

[[nodiscard]] bool hasHan(std::string_view text);
[[nodiscard]] bool hasKana(std::string_view text);
[[nodiscard]] bool allHan(std::string_view text);

// The text with its punctuation and other symbols left out, as MeCab sorts letters.
[[nodiscard]] std::string withoutSymbols(std::string_view text);

// The letters of text, each a whole UTF-8 sequence.
[[nodiscard]] std::vector<std::string> lettersOf(std::string_view text);

// The hiragana Japanese text is sung as, through UniDic's pronunciations: kanji and katakana as hiragana, a long
// vowel as the vowel it holds (今日 as きょお), the particles は, へ and を as わ, え and お. Letters the dictionary
// has no reading for stay as written.
[[nodiscard]] std::string japaneseReading(std::string_view text);

// The morae of a Japanese word's reading, one kana each with small kana joining the one before; empty when part of the
// word reads as no kana.
[[nodiscard]] std::vector<std::string> japaneseSyllables(std::string_view word);

// The toneless pinyin of each Chinese character of text, read with the phrases the characters form, with ü as v.
// Text must hold Chinese characters only; a character the table lacks stays as written.
[[nodiscard]] std::vector<std::string> pinyinOf(std::string_view text);

// Lyrics as a singer reads them: in "ja" each run of words parted by spaces as its hiragana, and in "zh" each Chinese
// character as its pinyin, parted from the text around it by spaces, read with the characters of its line. Lines that
// start with "[" stay as written, as does text in any other language.
[[nodiscard]] std::string spelledLyrics(std::string_view text, std::string_view language);

}  // namespace emerick::vocal
