#include "emerick/vocal/diffsinger_phonemizer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cmudict.hpp"
#include "emerick/core/words.hpp"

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

std::vector<std::string> wordPhonemes(const SungNote& note, const Lexicon& lexicon) {
    return sungWord(note, lexicon).phonemes;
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

TEST_CASE("a dictionary that repeats its entries reads every block") {
    const PhonemeDictionary dictionary = parseDictionary(R"(symbols:
- {symbol: a, type: vowel}
entries:
- {grapheme: SP, phonemes: [SP]}
entries:
- {grapheme: a, phonemes: [a]}
)");
    CHECK(dictionary.words.contains("SP"));
    CHECK(dictionary.words.at("a") == std::vector<std::string>{"a"});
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

namespace {

const std::string kGuessWords =
    "street S T R IY1 T\nlights L AY1 T S\nlight L AY1 T\nfog F AA1 G\nmake M EY1 K\nwalk W AO1 K\n"
    "want W AA1 N T\ndog D AO1 G\ncat K AE1 T\nquick K W IH1 K\nfast F AE1 S T\ntall T AO1 L\nsing S IH1 NG\n"
    "ride R AY1 D\nrid R IH1 D\nhope HH OW1 P\nhop HH AA1 P\nshine SH AY1 N\nshin SH IH1 N\n"
    "dog's D AO1 G Z\ndon't D OW1 N T\ncafe K AE1 F EY1\nrock R AA1 K\nn EH1 N\nroll R OW1 L\n"
    "fizz F IH1 Z\nhappy HH AE1 P IY0\nbays B EY1 Z\n"
    "call K AO1 L\ncal K AE1 L\npass P AE1 S\npas P AE1 Z\nstill S T IH1 L\nex EH1 K S\noh OW1\n";

struct GuessVoice {
    static constexpr std::string_view kVowels = " iy ay aa ih ey ao ae ah er eh ow ";
    static constexpr std::string_view kPhonemes =
        "s t r iy l ay z f aa g ih ng m ey k w ao d n ae ah er b eh sh hh ow p y";

    CmuDict english{kGuessWords};
    PhonemeDictionary dictionary;
    PhonemeTokens tokens{{"SP", 1}};
    Lexicon lexicon{.dictionary = &dictionary, .tokens = &tokens, .language = "", .cmudict = &english};

    explicit GuessVoice(std::string_view lacking = "") {
        std::string yaml = "symbols:\n";
        std::int64_t id = 2;
        for (const std::string_view phoneme : emerick::core::words(kPhonemes)) {
            if (phoneme == lacking) {
                continue;
            }
            const bool vowel = kVowels.contains(" " + std::string{phoneme} + " ");
            yaml += "- symbol: " + std::string{phoneme} + "\n  type: " + (vowel ? "vowel" : "stop") + "\n";
            tokens.emplace(std::string{phoneme}, id++);
        }
        dictionary = parseDictionary(yaml);
    }

    [[nodiscard]] SungWord sing(std::string lyric) const { return sungWord(note(0, 60, std::move(lyric)), lexicon); }
};

using Phonemes = std::vector<std::string>;

}  // namespace

TEST_CASE("an English word the dictionary lacks reads as a known stem and a suffix") {
    const GuessVoice voice;
    const auto check = [&](const std::string& word, const Phonemes& phonemes, const std::string& notice) {
        const SungWord sung = voice.sing(word);
        CHECK(sung.phonemes == phonemes);
        CHECK(sung.notice == word + " " + notice);
    };
    check("fogging", {"f", "aa", "g", "ih", "ng"}, "spelled as fog + ing");
    check("making", {"m", "ey", "k", "ih", "ng"}, "spelled as make + ing");
    check("walked", {"w", "ao", "k", "t"}, "spelled as walk + ed");
    check("wanted", {"w", "aa", "n", "t", "ih", "d"}, "spelled as want + ed");
    check("dogs", {"d", "ao", "g", "z"}, "spelled as dog + s");
    check("cats", {"k", "ae", "t", "s"}, "spelled as cat + s");
    check("quickly", {"k", "w", "ih", "k", "l", "iy"}, "spelled as quick + ly");
    check("faster", {"f", "ae", "s", "t", "er"}, "spelled as fast + er");
    check("tallest", {"t", "ao", "l", "ah", "s", "t"}, "spelled as tall + est");
    check("singin'", {"s", "ih", "ng", "ih", "n"}, "spelled as sing + in'");
}

TEST_CASE("a stem that ends in a vowel and one consonant tries its silent e first") {
    const GuessVoice voice;
    CHECK(voice.sing("ridin'").phonemes == Phonemes{"r", "ay", "d", "ih", "n"});
    CHECK(voice.sing("ridin'").notice == "ridin' spelled as ride + in'");
    CHECK(voice.sing("hopin'").phonemes == Phonemes{"hh", "ow", "p", "ih", "n"});
    CHECK(voice.sing("shinin'").phonemes == Phonemes{"sh", "ay", "n", "ih", "n"});
}

TEST_CASE("a doubled stem that is a word stays doubled, and an undoubled stem is tried when it is not") {
    const GuessVoice voice;
    CHECK(voice.sing("callin'").phonemes == Phonemes{"k", "ao", "l", "ih", "n"});
    CHECK(voice.sing("passin'").phonemes == Phonemes{"p", "ae", "s", "ih", "n"});
    CHECK(voice.sing("stillest").phonemes == Phonemes{"s", "t", "ih", "l", "ah", "s", "t"});
    CHECK(voice.sing("fogging").notice == "fogging spelled as fog + ing");
}

TEST_CASE("a stem of two letters takes a suffix") {
    const GuessVoice voice;
    CHECK(voice.sing("ex's").phonemes == Phonemes{"eh", "k", "s", "ih", "z"});
    CHECK(voice.sing("ex's").notice == "ex's spelled as ex + 's");
    CHECK(voice.sing("ohed").phonemes == Phonemes{"ow", "d"});
}

TEST_CASE("a stem that ends in i reads with its y, and a suffix needs a stem of three letters") {
    const GuessVoice voice;
    CHECK(voice.sing("happier").notice == "happier spelled as happy + er");
    CHECK(voice.sing("yeet").phonemes == Phonemes{"y", "iy", "t"});
    CHECK(voice.sing("yeet").notice == "yeet guessed from spelling");
    CHECK(voice.sing("fizzier").phonemes == Phonemes{"f", "ih", "z", "ih", "er"});
    CHECK(voice.sing("fizzier").notice == "fizzier guessed from spelling");
    CHECK(voice.sing("comfiest").notice == "comfiest guessed from spelling");
}

TEST_CASE("curly apostrophes and accents read as the plain letters") {
    const GuessVoice voice;
    CHECK(voice.sing("dog’s").phonemes == Phonemes{"d", "ao", "g", "z"});
    CHECK(voice.sing("don’t").phonemes == Phonemes{"d", "ow", "n", "t"});
    CHECK(voice.sing("donʼt").phonemes == Phonemes{"d", "ow", "n", "t"});
    CHECK(voice.sing("café").phonemes == Phonemes{"k", "ae", "f", "ey"});
    CHECK(voice.sing("CafÉ").notice.empty());
    CHECK(voice.sing("‘fogging’").notice == "fogging spelled as fog + ing");
}

TEST_CASE("a hyphenated word sings each of its parts") {
    const GuessVoice voice;
    const SungWord sung = voice.sing("rock-n-roll");
    CHECK(sung.phonemes == Phonemes{"r", "aa", "k", "eh", "n", "r", "ow", "l"});
    CHECK(sung.notice.empty());
    const SungWord guessed = voice.sing("rock-fogging");
    CHECK(guessed.phonemes == Phonemes{"r", "aa", "k", "f", "aa", "g", "ih", "ng"});
    CHECK(guessed.notice == "fogging spelled as fog + ing");
}

TEST_CASE("a notice names the word without its quotes and punctuation") {
    const GuessVoice voice;
    CHECK(voice.sing("\"Streetlights,\"").notice == "Streetlights spelled as street + lights");
}

TEST_CASE("a dictionary word the voice cannot sing reads as the next guess that it can") {
    const GuessVoice voice("z");
    const SungWord sung = voice.sing("bays");
    CHECK(sung.phonemes == Phonemes{"b", "ey", "s"});
    CHECK(sung.notice == "bays: the voice lacks z, guessed from spelling");
    CHECK_THROWS_WITH(GuessVoice("k").sing("cafe"), ContainsSubstring("\"k\""));
}

TEST_CASE("an English word the dictionary lacks reads as two dictionary words joined") {
    const GuessVoice voice;
    const SungWord sung = voice.sing("Streetlights");
    CHECK(sung.phonemes == Phonemes{"s", "t", "r", "iy", "t", "l", "ay", "t", "s"});
    CHECK(sung.notice == "Streetlights spelled as street + lights");
    CHECK(voice.sing("streetfogging").notice == "streetfogging spelled as street + fog + ing");
}

TEST_CASE("an English word that nothing matches reads from its spelling") {
    const GuessVoice voice;
    const SungWord sung = voice.sing("zorblax");
    CHECK(sung.phonemes == Phonemes{"z", "ao", "r", "b", "l", "ae", "k", "s"});
    CHECK(sung.notice == "zorblax guessed from spelling");
}

TEST_CASE("a guess the voice cannot sing falls through to the next one") {
    const GuessVoice voice("z");
    const SungWord sung = voice.sing("dogs");
    CHECK(sung.phonemes == Phonemes{"d", "aa", "g", "s"});
    CHECK(sung.notice == "dogs guessed from spelling");
    CHECK_THROWS_WITH(GuessVoice("k").sing("zorblax"), ContainsSubstring("is not in"));
}

TEST_CASE("spelled phonemes win over a guess, and a lyric with no letters still throws") {
    const GuessVoice voice;
    SungNote spelled = note(0, 60, "Streetlights");
    spelled.phonemes = {"s", "t"};
    const SungWord sung = sungWord(spelled, voice.lexicon);
    CHECK(sung.phonemes == Phonemes{"s", "t"});
    CHECK(sung.notice.empty());
    CHECK_THROWS_WITH(voice.sing("..."), ContainsSubstring("is not in"));
}

namespace {

const std::string kJapaneseDictionary = R"(symbols:
- {symbol: ja/ky, type: stop}
- {symbol: ja/t, type: stop}
- {symbol: ja/w, type: semivowel}
- {symbol: ja/o, type: vowel}
- {symbol: ja/u, type: vowel}
- {symbol: ja/a, type: vowel}
- {symbol: ja/cl, type: stop}
entries:
- {grapheme: kyo, phonemes: [ja/ky, ja/o]}
- {grapheme: u, phonemes: [ja/u]}
- {grapheme: o, phonemes: [ja/o]}
- {grapheme: wa, phonemes: [ja/w, ja/a]}
- {grapheme: to, phonemes: [ja/t, ja/o]}
- {grapheme: cl, phonemes: [ja/cl]}
)";

const std::string kChineseDictionary = R"(symbols:
- {symbol: zh/y, type: semivowel}
- {symbol: zh/in, type: vowel}
- {symbol: zh/h, type: fricative}
- {symbol: zh/ang, type: vowel}
- {symbol: zh/x, type: fricative}
- {symbol: zh/ing, type: vowel}
- {symbol: zh/uo, type: vowel}
entries:
- {grapheme: yin, phonemes: [zh/y, zh/in]}
- {grapheme: hang, phonemes: [zh/h, zh/ang]}
- {grapheme: xing, phonemes: [zh/x, zh/ing]}
- {grapheme: wo, phonemes: [zh/uo]}
)";

struct ScriptVoice {
    explicit ScriptVoice(const std::string& text, std::string language) : dictionary(parseDictionary(text)) {
        for (const auto& [word, phonemes] : dictionary.words) {
            for (const std::string& phoneme : phonemes) {
                tokens.emplace(phoneme, static_cast<std::int64_t>(tokens.size()));
            }
        }
        lexicon = {.dictionary = &dictionary, .tokens = &tokens, .language = std::move(language), .cmudict = nullptr};
    }

    PhonemeDictionary dictionary;
    PhonemeTokens tokens{{"SP", 0}};
    Lexicon lexicon;
};

}  // namespace

TEST_CASE("a lyric in kanji sings the morae of its reading and says how it was read") {
    for (const std::string language : {"ja", ""}) {
        const ScriptVoice voice(kJapaneseDictionary, language);
        const SungWord sung = sungWord(note(0, 60, "今日は"), voice.lexicon);
        CHECK(sung.phonemes == Phonemes{"ja/ky", "ja/o", "ja/o", "ja/w", "ja/a"});
        CHECK(sung.notice == "今日は read as きょおわ");
    }
    const ScriptVoice voice(kJapaneseDictionary, "ja");
    CHECK(sungWord(note(0, 60, "キョウ"), voice.lexicon).notice.empty());
    CHECK(sungWord(note(0, 60, "とっと"), voice.lexicon).phonemes == Phonemes{"ja/t", "ja/o", "ja/cl", "ja/t", "ja/o"});
    CHECK_THROWS_WITH(sungWord(note(0, 60, "空"), voice.lexicon), ContainsSubstring("\"そ\""));
}

TEST_CASE("a lyric reads without its punctuation") {
    const ScriptVoice voice(kJapaneseDictionary, "ja");
    CHECK(sungWord(note(0, 60, "今日は。"), voice.lexicon).phonemes ==
          Phonemes{"ja/ky", "ja/o", "ja/o", "ja/w", "ja/a"});
}

TEST_CASE("a lone kanji reads as Japanese on a voice with no language that spells Japanese") {
    const std::string dictionary = R"(symbols:
- {symbol: m, type: nasal}
- {symbol: e, type: vowel}
- {symbol: u, type: vowel}
- {symbol: t, type: stop}
entries:
- {grapheme: me, phonemes: [m, e]}
- {grapheme: mu, phonemes: [m, u]}
)";
    CHECK(sungWord(note(0, 60, "目"), ScriptVoice(dictionary, "").lexicon).phonemes == Phonemes{"m", "u"});
    const ScriptVoice japanese(dictionary + "- {grapheme: tsu, phonemes: [t, u]}\n", "");
    CHECK(sungWord(note(0, 60, "目"), japanese.lexicon).phonemes == Phonemes{"m", "e"});
}

TEST_CASE("a kanji word over several notes spreads its morae across them") {
    const ScriptVoice voice(kJapaneseDictionary, "ja");
    const std::vector<Sentence> sentences =
        sentencesOf({note(0.0, 60, "今日"), note(0.5, 62, "+"), note(1.0, 64, "は")}, voice.lexicon);
    REQUIRE(sentences.size() == 1);
    CHECK(sentences[0] == Sentence{{.start = -0.5, .pitch = 60, .phonemes = {"SP", "ja/ky"}},
                                   {.start = 0.0, .pitch = 60, .phonemes = {"ja/o"}},
                                   {.start = 0.5, .pitch = 62, .phonemes = {"ja/o", "ja/w"}},
                                   {.start = 1.0, .pitch = 64, .phonemes = {"ja/a"}},
                                   {.start = 1.5, .pitch = 64, .phonemes = {}}});
}

TEST_CASE("chinese characters on their own notes read as pinyin with the phrase they form") {
    for (const std::string language : {"zh", ""}) {
        const ScriptVoice voice(kChineseDictionary, language);
        std::vector<std::string> notices;
        const std::vector<Sentence> sentences =
            sentencesOf({note(0.0, 60, "我"), note(0.5, 60, "银"), note(1.0, 60, "行")}, voice.lexicon, &notices);
        REQUIRE(sentences.size() == 1);
        CHECK(sentences[0][2].phonemes == Phonemes{"zh/in", "zh/h"});
        CHECK(sentences[0][3].phonemes == Phonemes{"zh/ang"});
        CHECK(notices == std::vector<std::string>{"行 read as hang"});
        notices.clear();
        CHECK(sentencesOf({note(0.0, 60, "行")}, voice.lexicon, &notices)[0][1].phonemes == Phonemes{"zh/ing"});
        CHECK(notices.empty());
    }
}

TEST_CASE("sentences collect a notice for each guessed word") {
    const GuessVoice voice;
    std::vector<std::string> notices;
    static_cast<void>(sentencesOf({note(0.0, 60, "fogging"), note(1.0, 60, "walk")}, voice.lexicon, &notices));
    CHECK(notices == std::vector<std::string>{"fogging spelled as fog + ing"});
    notices.clear();
    static_cast<void>(sentencesOf({note(0.0, 60, "fogging"), note(1.0, 60, "Fogging!"), note(2.0, 60, "fogging")},
                                  voice.lexicon, &notices));
    CHECK(notices == std::vector<std::string>{"fogging spelled as fog + ing", "Fogging spelled as fog + ing"});
}
