#include "kana.hpp"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

using namespace emerick::vocal;

TEST_CASE("a word splits into its syllables as hiragana") {
    using Syllables = std::vector<std::string>;
    CHECK(syllablesOf("sakura") == Syllables{"さ", "く", "ら"});
    CHECK(syllablesOf("サクラ") == Syllables{"さ", "く", "ら"});
    CHECK(syllablesOf("きょうと") == Syllables{"きょ", "う", "と"});
    CHECK(syllablesOf("kyouto") == Syllables{"きょ", "う", "と"});
    CHECK(syllablesOf("konnichiwa") == Syllables{"こ", "ん", "に", "ち", "わ"});
    CHECK(syllablesOf("anna") == Syllables{"あ", "ん", "な"});
    CHECK(syllablesOf("hon") == Syllables{"ほ", "ん"});
    CHECK(syllablesOf("matte") == Syllables{"ま", "っ", "て"});
    CHECK(syllablesOf("hello").empty());
}
