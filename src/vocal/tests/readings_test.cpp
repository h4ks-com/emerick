#include "emerick/vocal/readings.hpp"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

using namespace emerick::vocal;
using Syllables = std::vector<std::string>;

TEST_CASE("japanese text reads as hiragana with the reading of each word") {
    CHECK(japaneseReading("今日は") == "きょうわ");
    CHECK(japaneseReading("君の名前を呼んだ") == "きみのなまえおよんだ");
    CHECK(japaneseReading("明日へ続く道を歩いていく") == "あしたえつづくみちおあるいていく");
    CHECK(japaneseReading("愛してると言えなくて") == "あいしてるといえなくて");
    CHECK(japaneseReading("二人の夢は終わらない") == "ふたりのゆめわおわらない");
    CHECK(japaneseReading("東京の空") == "とうきょうのそら");
}

TEST_CASE("katakana reads as hiragana and a long vowel mark as the vowel it holds") {
    CHECK(japaneseReading("メロディーが聞こえる") == "めろでぃいがきこえる");
    CHECK(japaneseReading("ラブソング") == "らぶそんぐ");
    CHECK(japaneseReading("さくら") == "さくら");
}

TEST_CASE("japanese text the dictionary cannot read keeps its letters") {
    CHECK(japaneseReading("Hello") == "Hello");
    CHECK(japaneseReading("").empty());
}

TEST_CASE("a japanese word splits into the morae of its reading") {
    CHECK(japaneseSyllables("今日") == Syllables{"きょ", "う"});
    CHECK(japaneseSyllables("今日は") == Syllables{"きょ", "う", "わ"});
    CHECK(japaneseSyllables("ちょっと") == Syllables{"ちょ", "っ", "と"});
    CHECK(japaneseSyllables("か") == Syllables{"か"});
    CHECK(japaneseSyllables("Hello").empty());
}

TEST_CASE("chinese characters read as toneless pinyin with the phrases they form") {
    CHECK(pinyinOf("我爱你") == Syllables{"wo", "ai", "ni"});
    CHECK(pinyinOf("月亮") == Syllables{"yue", "liang"});
    CHECK(pinyinOf("银行") == Syllables{"yin", "hang"});
    CHECK(pinyinOf("行走") == Syllables{"xing", "zou"});
    CHECK(pinyinOf("绿") == Syllables{"lv"});
}

TEST_CASE("the script of a lyric is told from its letters") {
    CHECK(hasHan("今日は"));
    CHECK(hasKana("今日は"));
    CHECK(allHan("月亮"));
    CHECK_FALSE(allHan("今日は"));
    CHECK_FALSE(hasHan("きょう"));
    CHECK_FALSE(hasKana("hello"));
    CHECK(lettersOf("月亮a") == Syllables{"月", "亮", "a"});
}

TEST_CASE("lyrics spell as the singer reads them, line by line") {
    CHECK(spelledLyrics("今日は 夜の向こう 続き", "ja") == "きょうわ よるのむこう つづき");
    CHECK(spelledLyrics("[chorus]\n君の名前を呼んだ\n\n空", "ja") == "[chorus]\nきみのなまえおよんだ\n\nそら");
    CHECK(spelledLyrics("我爱你 月亮", "zh") == "wo ai ni yue liang");
    CHECK(spelledLyrics("我爱you 银 行", "zh") == "wo ai you yin hang");
    CHECK(spelledLyrics("  [verse]\n很美丽", "zh") == "  [verse]\nhen mei li");
    CHECK(spelledLyrics("hold me 今日", "en") == "hold me 今日");
}

TEST_CASE("a word of one kana spells as written, as the singers sing it") {
    CHECK(spelledLyrics("今日 は ハ", "ja") == "きょう は は");
}

TEST_CASE("a long phrase keeps its reading over a shorter phrase inside it") {
    CHECK(pinyinOf("上行") == Syllables{"shang", "hang"});
    CHECK(pinyinOf("上行下效") == Syllables{"shang", "xing", "xia", "xiao"});
}

TEST_CASE("a long run of one script reads letter by letter in bounded time") {
    std::string katakana;
    for (int letter = 0; letter < 20000; ++letter) {
        katakana += "カ";
    }
    CHECK(japaneseSyllables(katakana).size() == 20000);
}
