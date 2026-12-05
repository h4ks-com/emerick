#include "kana.hpp"

#include <QString>
#include <algorithm>
#include <array>
#include <utility>

namespace emerick::vocal {

namespace {

using Pair = std::pair<std::string_view, std::string_view>;

constexpr auto kRomaji = std::to_array<Pair>({
    {"a", "あ"},     {"i", "い"},     {"u", "う"},     {"e", "え"},     {"o", "お"},     {"ka", "か"},
    {"ki", "き"},    {"ku", "く"},    {"ke", "け"},    {"ko", "こ"},    {"sa", "さ"},    {"shi", "し"},
    {"si", "し"},    {"su", "す"},    {"se", "せ"},    {"so", "そ"},    {"ta", "た"},    {"chi", "ち"},
    {"ti", "ち"},    {"tsu", "つ"},   {"tu", "つ"},    {"te", "て"},    {"to", "と"},    {"na", "な"},
    {"ni", "に"},    {"nu", "ぬ"},    {"ne", "ね"},    {"no", "の"},    {"ha", "は"},    {"hi", "ひ"},
    {"fu", "ふ"},    {"hu", "ふ"},    {"he", "へ"},    {"ho", "ほ"},    {"ma", "ま"},    {"mi", "み"},
    {"mu", "む"},    {"me", "め"},    {"mo", "も"},    {"ya", "や"},    {"yu", "ゆ"},    {"yo", "よ"},
    {"ra", "ら"},    {"ri", "り"},    {"ru", "る"},    {"re", "れ"},    {"ro", "ろ"},    {"wa", "わ"},
    {"wo", "を"},    {"n", "ん"},     {"nn", "ん"},    {"ga", "が"},    {"gi", "ぎ"},    {"gu", "ぐ"},
    {"ge", "げ"},    {"go", "ご"},    {"za", "ざ"},    {"ji", "じ"},    {"zi", "じ"},    {"zu", "ず"},
    {"ze", "ぜ"},    {"zo", "ぞ"},    {"da", "だ"},    {"di", "ぢ"},    {"du", "づ"},    {"de", "で"},
    {"do", "ど"},    {"ba", "ば"},    {"bi", "び"},    {"bu", "ぶ"},    {"be", "べ"},    {"bo", "ぼ"},
    {"pa", "ぱ"},    {"pi", "ぴ"},    {"pu", "ぷ"},    {"pe", "ぺ"},    {"po", "ぽ"},    {"kya", "きゃ"},
    {"kyu", "きゅ"}, {"kyo", "きょ"}, {"sha", "しゃ"}, {"shu", "しゅ"}, {"sho", "しょ"}, {"she", "しぇ"},
    {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"cho", "ちょ"}, {"che", "ちぇ"}, {"nya", "にゃ"}, {"nyu", "にゅ"},
    {"nyo", "にょ"}, {"hya", "ひゃ"}, {"hyu", "ひゅ"}, {"hyo", "ひょ"}, {"mya", "みゃ"}, {"myu", "みゅ"},
    {"myo", "みょ"}, {"rya", "りゃ"}, {"ryu", "りゅ"}, {"ryo", "りょ"}, {"gya", "ぎゃ"}, {"gyu", "ぎゅ"},
    {"gyo", "ぎょ"}, {"ja", "じゃ"},  {"ju", "じゅ"},  {"jo", "じょ"},  {"je", "じぇ"},  {"bya", "びゃ"},
    {"byu", "びゅ"}, {"byo", "びょ"}, {"pya", "ぴゃ"}, {"pyu", "ぴゅ"}, {"pyo", "ぴょ"}, {"fa", "ふぁ"},
    {"fi", "ふぃ"},  {"fe", "ふぇ"},  {"fo", "ふぉ"},
});

constexpr auto kVowelRows = std::to_array<std::pair<std::u16string_view, std::string_view>>({
    {u"あかさたなはまやらわがざだばぱぁゃゎ", "a"},
    {u"いきしちにひみりぎじぢびぴぃ", "i"},
    {u"うくすつぬふむゆるぐずづぶぷぅゅ", "u"},
    {u"えけせてねへめれげぜでべぺぇ", "e"},
    {u"おこそとのほもよろをごぞどぼぽぉょ", "o"},
    {u"ん", "n"},
});

constexpr auto kVowelKana = std::to_array<Pair>({
    {"a", "あ"},
    {"i", "い"},
    {"u", "う"},
    {"e", "え"},
    {"o", "お"},
    {"n", "ん"},
});

constexpr char16_t kFirstKatakana = u'ァ';
constexpr char16_t kLastKatakana = u'ヶ';
constexpr char16_t kFirstHiragana = u'ぁ';
constexpr char16_t kLastHiragana = u'ゖ';
constexpr char16_t kKatakanaToHiragana = u'ァ' - u'ぁ';

char16_t toHiragana(char16_t letter) {
    return letter >= kFirstKatakana && letter <= kLastKatakana ? static_cast<char16_t>(letter - kKatakanaToHiragana)
                                                               : letter;
}

bool isHiragana(QChar letter) { return letter.unicode() >= kFirstHiragana && letter.unicode() <= kLastHiragana; }

}  // namespace

std::optional<std::string> hiraganaOf(std::string_view lyric) {
    QString text = QString::fromUtf8(lyric.data(), static_cast<qsizetype>(lyric.size())).trimmed();
    for (QChar& letter : text) {
        letter = QChar(toHiragana(letter.unicode()));
    }
    if (!text.isEmpty() && std::ranges::all_of(text, isHiragana)) {
        return text.toStdString();
    }
    const std::string romaji = text.toLower().toStdString();
    const auto* found = std::ranges::find(kRomaji, romaji, &Pair::first);
    if (found == kRomaji.end()) {
        return std::nullopt;
    }
    return std::string(found->second);
}

std::optional<std::string> romajiOf(std::string_view lyric) {
    QString text = QString::fromUtf8(lyric.data(), static_cast<qsizetype>(lyric.size())).trimmed();
    for (QChar& letter : text) {
        letter = QChar(toHiragana(letter.unicode()));
    }
    if (text.isEmpty() || !std::ranges::all_of(text, isHiragana)) {
        return std::nullopt;
    }
    const auto* found = std::ranges::find(kRomaji, text.toStdString(), &Pair::second);
    if (found == kRomaji.end()) {
        return std::nullopt;
    }
    return std::string(found->first);
}

std::optional<std::string> vowelOf(std::string_view syllable) {
    const QString text = QString::fromUtf8(syllable.data(), static_cast<qsizetype>(syllable.size())).trimmed();
    if (text.isEmpty()) {
        return std::nullopt;
    }
    const char16_t last = toHiragana(text.back().toLower().unicode());
    if (last < u'\x80') {
        const char letter = static_cast<char>(last);
        if (std::string_view("aeioun").contains(letter)) {
            return std::string(1, letter);
        }
        return std::nullopt;
    }
    const auto* row =
        std::ranges::find_if(kVowelRows, [last](const auto& entry) { return entry.first.contains(last); });
    if (row == kVowelRows.end()) {
        return std::nullopt;
    }
    return std::string(row->second);
}

std::string vowelKana(std::string_view vowel) {
    const auto* found = std::ranges::find(kVowelKana, vowel, &Pair::first);
    return found == kVowelKana.end() ? std::string(vowel) : std::string(found->second);
}

}  // namespace emerick::vocal
