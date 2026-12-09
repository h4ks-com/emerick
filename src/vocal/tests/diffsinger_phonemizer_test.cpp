#include "emerick/vocal/diffsinger_phonemizer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <string>
#include <vector>

#include "cmudict.hpp"

using namespace emerick::vocal;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::string kDictionary = R"(symbols:
- symbol: en/hh
  type: fricative
- symbol: en/ax
  type: vowel
- symbol: en/l
  type: liquid
- symbol: en/ow
  type: vowel
- symbol: en/m
  type: nasal
- symbol: en/ay
  type: vowel
- symbol: en/f
  type: fricative
- symbol: en/r
  type: liquid
- symbol: en/eh
  type: vowel
- symbol: en/n
  type: nasal
- symbol: en/d
  type: stop
entries:
- grapheme: hello
  phonemes:
  - en/hh
  - en/ax
  - en/l
  - en/ow
- grapheme: my
  phonemes:
  - en/m
  - en/ay
  - en/zz
- grapheme: friend
  phonemes: [en/f, en/r, en/eh, en/n, en/d]
- grapheme: shi
  phonemes: [en/f, en/ay]
)";

struct Voice {
    PhonemeDictionary dictionary = parseDictionary(kDictionary);
    PhonemeTokens tokens{{"SP", 1},     {"AP", 2},    {"en/hh", 3}, {"en/ax", 4}, {"en/l", 5},
                         {"en/ow", 6},  {"en/m", 7},  {"en/ay", 8}, {"en/f", 9},  {"en/r", 10},
                         {"en/eh", 11}, {"en/n", 12}, {"en/d", 13}};
    Lexicon lexicon{.dictionary = &dictionary, .tokens = &tokens, .language = "en"};
};

SungNote note(double start, int pitch, std::string lyric) {
    return {.start = start, .length = 0.5, .pitch = pitch, .lyric = std::move(lyric), .phonemes = {}};
}

}  // namespace

TEST_CASE("a dictionary keeps the kinds of its symbols and drops phonemes it does not list") {
    const Voice voice;
    CHECK(voice.dictionary.isVowel("en/ax"));
    CHECK(voice.dictionary.isGlide("en/l"));
    CHECK_FALSE(voice.dictionary.isVowel("en/hh"));
    CHECK(voice.dictionary.isVowel("SP"));
    CHECK(voice.dictionary.words.at("my") == std::vector<std::string>{"en/m", "en/ay"});
    CHECK_THROWS_AS(parseDictionary("symbols: [a, b"), SingError);
}

TEST_CASE("a word reads its phonemes from the dictionary, in lower case when it must") {
    const Voice voice;
    CHECK(wordPhonemes(note(0, 60, "HELLO"), voice.lexicon) ==
          std::vector<std::string>{"en/hh", "en/ax", "en/l", "en/ow"});
    CHECK(wordPhonemes(note(0, 60, "AP"), voice.lexicon) == std::vector<std::string>{"AP"});
}

TEST_CASE("a kana lyric reads the dictionary entry of its romaji") {
    const Voice voice;
    CHECK(wordPhonemes(note(0, 60, "し"), voice.lexicon) == std::vector<std::string>{"en/f", "en/ay"});
    CHECK(wordPhonemes(note(0, 60, "シ"), voice.lexicon) == std::vector<std::string>{"en/f", "en/ay"});
}

TEST_CASE("spelled phonemes take the language prefix the voice needs") {
    const Voice voice;
    SungNote spelled = note(0, 60, "whatever");
    spelled.phonemes = {"hh", "en/ax"};
    CHECK(wordPhonemes(spelled, voice.lexicon) == std::vector<std::string>{"en/hh", "en/ax"});
    spelled.phonemes = {"zz"};
    CHECK_THROWS_WITH(wordPhonemes(spelled, voice.lexicon), ContainsSubstring("\"zz\""));
}

TEST_CASE("a word the dictionary lacks throws naming the word") {
    const Voice voice;
    CHECK_THROWS_WITH(wordPhonemes(note(0, 60, "blorp"), voice.lexicon), ContainsSubstring("\"blorp\""));
}

TEST_CASE("a word splits at its vowels, a glide after a consonant opening its syllable") {
    const Voice voice;
    const std::vector<std::string> hello{"en/hh", "en/ax", "en/l", "en/ow"};
    CHECK(splitWord(hello, 2, voice.dictionary) ==
          std::vector<std::vector<std::string>>{{"en/hh"}, {"en/ax", "en/l"}, {"en/ow"}});
    CHECK(splitWord(hello, 1, voice.dictionary) ==
          std::vector<std::vector<std::string>>{{"en/hh"}, {"en/ax", "en/l", "en/ow"}});
    CHECK(splitWord({"en/f", "en/r", "en/eh", "en/n", "en/d"}, 1, voice.dictionary) ==
          std::vector<std::vector<std::string>>{{"en/f"}, {"en/r", "en/eh", "en/n", "en/d"}});
}

TEST_CASE("notes become sentences of phoneme groups, with + for the next syllable and - holding the vowel") {
    const Voice voice;
    const std::vector<SungNote> notes{note(0.0, 60, "hello"), note(0.5, 62, "+"), note(1.0, 64, "my"),
                                      note(1.5, 65, "-"), note(3.0, 67, "friend")};
    const std::vector<Sentence> sentences = sentencesOf(notes, voice.lexicon);
    REQUIRE(sentences.size() == 2);
    CHECK(sentences[0] == Sentence{{.start = -0.5, .pitch = 60, .phonemes = {"SP", "en/hh"}},
                                   {.start = 0.0, .pitch = 60, .phonemes = {"en/ax", "en/l"}},
                                   {.start = 0.5, .pitch = 62, .phonemes = {"en/ow", "en/m"}},
                                   {.start = 1.0, .pitch = 64, .phonemes = {"en/ay"}},
                                   {.start = 2.0, .pitch = 65, .phonemes = {}}});
    CHECK(sentences[1] == Sentence{{.start = 2.5, .pitch = 67, .phonemes = {"SP", "en/f"}},
                                   {.start = 3.0, .pitch = 67, .phonemes = {"en/r", "en/eh", "en/n", "en/d"}},
                                   {.start = 3.5, .pitch = 67, .phonemes = {}}});
}

TEST_CASE("a first note that continues a word is refused") {
    const Voice voice;
    CHECK_THROWS_WITH(sentencesOf({note(0, 60, "+")}, voice.lexicon), ContainsSubstring("continues no word"));
}

TEST_CASE("an English word the dictionary lacks reads its CMUdict pronunciation, mapped onto the voice's phonemes") {
    Voice voice;
    const CmuDict english("hold HH OW1 L D\nmy M AY1\nrare R EH1 R\n");
    voice.lexicon.cmudict = &english;
    CHECK(wordPhonemes(note(0, 60, "Hold,"), voice.lexicon) ==
          std::vector<std::string>{"en/hh", "en/ow", "en/l", "en/d"});
    CHECK(wordPhonemes(note(0, 60, "rare"), voice.lexicon) == std::vector<std::string>{"en/r", "en/eh", "en/r"});

    voice.tokens = {{"SP", 1}, {"hh", 2}, {"ow", 3}, {"l", 4}, {"d", 5}};
    voice.dictionary = parseDictionary(
        "symbols: [{symbol: hh, type: fricative}, {symbol: ow, type: vowel}, "
        "{symbol: l, type: liquid}, {symbol: d, type: stop}]");
    voice.lexicon.language = "en";
    CHECK(wordPhonemes(note(0, 60, "hold"), voice.lexicon) == std::vector<std::string>{"hh", "ow", "l", "d"});
}

TEST_CASE("a CMUdict phoneme the voice names another way maps to its close equivalent, and one it lacks throws") {
    const CmuDict english("what W AH1 T\nrare R EH1 R\n");
    PhonemeDictionary dictionary = parseDictionary(
        "symbols: [{symbol: w, type: semivowel}, {symbol: ax, type: vowel}, "
        "{symbol: t, type: stop}, {symbol: r, type: liquid}]");
    const PhonemeTokens tokens{{"SP", 1}, {"w", 2}, {"ax", 3}, {"t", 4}, {"r", 5}};
    const Lexicon lexicon{.dictionary = &dictionary, .tokens = &tokens, .language = "en", .cmudict = &english};
    CHECK(wordPhonemes(note(0, 60, "what"), lexicon) == std::vector<std::string>{"w", "ax", "t"});
    CHECK_THROWS_WITH(wordPhonemes(note(0, 60, "rare"), lexicon), ContainsSubstring("\"eh\""));
}

TEST_CASE("the voice's own dictionary wins over CMUdict, and a word in neither says to spell it in brackets") {
    Voice voice;
    const CmuDict english("hello HH EH1 L OW1\n");
    voice.lexicon.cmudict = &english;
    CHECK(wordPhonemes(note(0, 60, "hello"), voice.lexicon) ==
          std::vector<std::string>{"en/hh", "en/ax", "en/l", "en/ow"});
    CHECK_THROWS_WITH(wordPhonemes(note(0, 60, "blorp"), voice.lexicon), ContainsSubstring("[hh ow l d]"));
}

TEST_CASE("the bundled CMUdict holds the common words with their stress removed") {
    CHECK(bundledCmuDict().find("alright") == std::vector<std::string>{"ao", "l", "r", "ay", "t"});
    CHECK_FALSE(bundledCmuDict().find("blorpzzx"));
}

TEST_CASE("a CMUdict entry keeps its first pronunciation, and comments, alternates and carriage returns add nothing") {
    const CmuDict english(
        ";;; a comment line\n"
        "aalborg AO1 L B AO0 R G # place, danish\r\n"
        "hold HH OW1 L D\n"
        "hold(2) HH OW0 L D AH0\n"
        "tab\tT\tAE1\tB\n");
    CHECK(english.find("aalborg") == std::vector<std::string>{"ao", "l", "b", "ao", "r", "g"});
    CHECK(english.find("hold") == std::vector<std::string>{"hh", "ow", "l", "d"});
    CHECK_FALSE(english.find("hold(2)"));
    CHECK(english.find("tab") == std::vector<std::string>{"t", "ae", "b"});
    CHECK_FALSE(english.find(";;;"));
}

TEST_CASE("a lyric that is a phoneme of the voice sings that phoneme, whatever CMUdict says of the word") {
    const CmuDict english("ah AA1\nthe DH AH0\n");
    const PhonemeDictionary dictionary = parseDictionary(
        "symbols: [{symbol: ah, type: vowel}, {symbol: aa, type: vowel}, {symbol: dh, type: fricative}]");
    const PhonemeTokens tokens{{"SP", 1}, {"ah", 2}, {"aa", 3}, {"dh", 4}};
    const Lexicon lexicon{.dictionary = &dictionary, .tokens = &tokens, .language = "en", .cmudict = &english};
    CHECK(wordPhonemes(note(0, 60, "ah"), lexicon) == std::vector<std::string>{"ah"});
    CHECK(wordPhonemes(note(0, 60, "the"), lexicon) == std::vector<std::string>{"dh", "ah"});
}

TEST_CASE("punctuation and quotes around a lyric do not hide it from CMUdict") {
    Voice voice;
    const CmuDict english("rare R EH1 R\n");
    voice.lexicon.cmudict = &english;
    const std::vector<std::string> rare{"en/r", "en/eh", "en/r"};
    CHECK(wordPhonemes(note(0, 60, "'rare'"), voice.lexicon) == rare);
    CHECK(wordPhonemes(note(0, 60, "\"Rare,\""), voice.lexicon) == rare);
}

TEST_CASE("a CMUdict word that holds punctuation matches as written") {
    Voice voice;
    const CmuDict english("a.m. EH1 M\n");
    voice.lexicon.cmudict = &english;
    CHECK(wordPhonemes(note(0, 60, "A.M."), voice.lexicon) == std::vector<std::string>{"en/eh", "en/m"});
}
