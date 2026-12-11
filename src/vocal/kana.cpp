#include "kana.hpp"

#include <QString>
#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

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

constexpr std::u16string_view kSmallKana = u"ぁぃぅぇぉゃゅょゎ";
constexpr std::size_t kLongestRomaji = 3;
constexpr std::string_view kVowelsAndN = "aiueon";
constexpr std::string_view kVowelsAndY = "aiueoy";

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

std::string asHiragana(std::string_view text) {
    QString letters = QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
    for (QChar& letter : letters) {
        letter = QChar(toHiragana(letter.unicode()));
    }
    return letters.toStdString();
}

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

std::vector<std::string> syllablesOf(std::string_view word) {
    QString text = QString::fromUtf8(word.data(), static_cast<qsizetype>(word.size())).trimmed();
    for (QChar& letter : text) {
        letter = QChar(toHiragana(letter.unicode()));
    }
    std::vector<std::string> syllables;
    if (!text.isEmpty() && std::ranges::all_of(text, isHiragana)) {
        QString syllable;
        for (const QChar letter : text) {
            if (!syllable.isEmpty() && !kSmallKana.contains(letter.unicode())) {
                syllables.push_back(syllable.toStdString());
                syllable.clear();
            }
            syllable += letter;
        }
        syllables.push_back(syllable.toStdString());
        return syllables;
    }
    const std::string romaji = text.toLower().toStdString();
    for (std::size_t at = 0; at < romaji.size();) {
        if (at + 1 < romaji.size() && romaji[at] == romaji[at + 1] && !kVowelsAndN.contains(romaji[at])) {
            syllables.emplace_back("っ");
            ++at;
            continue;
        }
        // We read "nn" before a vowel or y as ん and the n of the next syllable.
        if (romaji.substr(at, 2) == "nn" && at + 2 < romaji.size() && kVowelsAndY.contains(romaji[at + 2])) {
            syllables.emplace_back("ん");
            ++at;
            continue;
        }
        std::size_t length = kLongestRomaji;
        while (length > 0 && !std::ranges::contains(kRomaji, romaji.substr(at, length), &Pair::first)) {
            --length;
        }
        if (length == 0) {
            return {};
        }
        syllables.emplace_back(std::ranges::find(kRomaji, romaji.substr(at, length), &Pair::first)->second);
        at += length;
    }
    return syllables;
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
