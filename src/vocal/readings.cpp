#include "emerick/vocal/readings.hpp"

#include <QByteArray>
#include <QFile>
#include <QResource>
#include <QString>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "emerick/vocal/singer.hpp"
#include "kana.hpp"

namespace emerick::vocal {

namespace {

constexpr std::uint16_t kFormatVersion = 1;
constexpr std::string_view kJapaneseMagic = "EMJA";
constexpr std::u32string_view kKanjiNumerals = U"〇一二三四五六七八九十百千万億兆";
constexpr char16_t kLongVowel = u'ー';
// MeCab's default max-grouping-size: a longer run of one category forms no single unknown word.
constexpr std::size_t kMaxGroupedLetters = 24;
constexpr unsigned kContinuationMask = 0xC0U;
constexpr unsigned kContinuationBits = 0x80U;
constexpr unsigned kPayloadBits = 6;
constexpr unsigned kPayloadMask = 0x3FU;
constexpr unsigned char kAscii = 0x80;

struct Range {
    char32_t first;
    char32_t last;
};

constexpr std::array kHanRanges{Range{U'々', U'〇'}, Range{U'㐀', U'䶿'}, Range{U'一', U'鿿'}, Range{U'豈', U'﫿'},
                                Range{U'\U00020000', U'\U0002FFFF'}};
constexpr std::array kKanaRanges{Range{U'ぁ', U'ヿ'}, Range{U'ㇰ', U'ㇿ'}, Range{U'ｦ', U'ﾟ'}};

bool inRanges(char32_t letter, std::span<const Range> ranges) {
    return std::ranges::any_of(ranges,
                               [letter](const Range& range) { return letter >= range.first && letter <= range.last; });
}

bool startsLetter(char byte) { return (static_cast<unsigned char>(byte) & kContinuationMask) != kContinuationBits; }

std::vector<std::string_view> letterViews(std::string_view text) {
    std::vector<std::string_view> letters;
    for (std::size_t at = 0; at < text.size();) {
        std::size_t next = at + 1;
        while (next < text.size() && !startsLetter(text[next])) {
            ++next;
        }
        letters.push_back(text.substr(at, next - at));
        at = next;
    }
    return letters;
}

char32_t codepointOf(std::string_view letter) {
    const auto lead = static_cast<unsigned char>(letter.front());
    if (lead < kAscii) {
        return lead;
    }
    char32_t value = lead & (kPayloadMask >> (letter.size() - 1));
    for (const char byte : letter.substr(1)) {
        value = (value << kPayloadBits) | (static_cast<unsigned char>(byte) & kPayloadMask);
    }
    return value;
}

bool isHanLetter(std::string_view letter) { return inRanges(codepointOf(letter), kHanRanges); }

bool isSpace(char32_t letter) { return letter == U' ' || letter == U'\t' || letter == U'\r' || letter == U'　'; }

// MeCab's character category of a letter, which picks how it reads the words the dictionary lacks.
std::string_view categoryOf(char32_t letter) {
    if (kKanjiNumerals.contains(letter)) {
        return "KANJINUMERIC";
    }
    if (letter >= U'ぁ' && letter <= U'ゟ') {
        return "HIRAGANA";
    }
    if (inRanges(letter, kKanaRanges)) {
        return "KATAKANA";
    }
    if (inRanges(letter, kHanRanges)) {
        return "KANJI";
    }
    if (isSpace(letter)) {
        return "SPACE";
    }
    if ((letter >= U'0' && letter <= U'9') || (letter >= U'０' && letter <= U'９')) {
        return "NUMERIC";
    }
    if ((letter >= U'a' && letter <= U'z') || (letter >= U'A' && letter <= U'Z') ||
        (letter >= U'Ａ' && letter <= U'Ｚ') || (letter >= U'ａ' && letter <= U'ｚ')) {
        return "ALPHA";
    }
    if (letter >= U'Ͱ' && letter <= U'Ͽ') {
        return "GREEK";
    }
    if (letter >= U'Ѐ' && letter <= U'ӿ') {
        return "CYRILLIC";
    }
    return "SYMBOL";
}

std::string withVowelsHeld(const std::string& reading) {
    QString held;
    for (const QChar letter : QString::fromStdString(reading)) {
        const std::optional<std::string> vowel =
            letter == kLongVowel && !held.isEmpty() ? vowelOf(QString(held.back()).toStdString()) : std::nullopt;
        held += vowel ? QString::fromStdString(vowelKana(*vowel)) : QString(letter);
    }
    return held.toStdString();
}

// We keep the Japanese readings uncompressed in the binary and read them in place, so the connection costs load only
// where a lyric looks them up.
std::string_view bundledInPlace(const char* path) {
    const QResource resource(path);
    if (!resource.isValid() || resource.compressionAlgorithm() != QResource::NoCompression) {
        throw SingError("the bundled Japanese readings are missing");
    }
    return {reinterpret_cast<const char*>(resource.data()), static_cast<std::size_t>(resource.size())};
}

QByteArray bundled(const char* path, const std::string& name) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        throw SingError("the bundled " + name + " readings are missing");
    }
    return file.readAll();
}

class Cursor {
public:
    explicit Cursor(std::string_view bytes) : at_(bytes.data()), end_(bytes.data() + bytes.size()) {}

    [[nodiscard]] const char* position() const { return at_; }

    template <typename Number>
    Number number() {
        Number value{};
        std::memcpy(&value, take(sizeof(Number)), sizeof(Number));
        return value;
    }

    std::string_view text() {
        const auto length = number<std::uint8_t>();
        return {take(length), length};
    }

    const char* take(std::size_t count) {
        if (std::cmp_less(end_ - at_, count)) {
            throw SingError("the bundled Japanese readings are damaged");
        }
        const char* taken = at_;
        at_ += count;
        return taken;
    }

private:
    const char* at_;
    const char* end_;
};

struct Word {
    std::uint16_t id = 0;
    std::int16_t cost = 0;
    std::string_view reading;
};

struct Category {
    bool invoke = false;
    bool group = false;
    std::size_t length = 0;
    std::vector<Word> unknown;
};

// A word of the best path through a text: where it ends, in letters, its context id, its cost from the start and the
// word before it.
struct Node {
    std::size_t end = 0;
    std::uint16_t id = 0;
    std::int64_t total = 0;
    std::optional<std::size_t> previous;
    std::string_view surface;
    std::string_view reading;
};

std::string_view surfaceOf(const char* record) {
    return {record + 1, static_cast<std::size_t>(static_cast<unsigned char>(*record))};
}

class Japanese {
public:
    explicit Japanese(std::string_view bytes) : bytes_(bytes) {
        Cursor cursor(bytes_);
        if (std::string_view(cursor.take(kJapaneseMagic.size()), kJapaneseMagic.size()) != kJapaneseMagic ||
            cursor.number<std::uint16_t>() != kFormatVersion) {
            throw SingError("the bundled Japanese readings are damaged");
        }
        size_ = cursor.number<std::uint16_t>();
        costs_ = cursor.take(size_ * size_ * sizeof(std::int16_t));
        const auto categoryCount = cursor.number<std::uint8_t>();
        for (std::uint8_t index = 0; index < categoryCount; ++index) {
            const std::string_view name = cursor.text();
            Category& category = categories_[name];
            category.invoke = cursor.number<std::uint8_t>() != 0;
            category.group = cursor.number<std::uint8_t>() != 0;
            category.length = cursor.number<std::uint8_t>();
            const auto unknownCount = cursor.number<std::uint16_t>();
            for (std::uint16_t word = 0; word < unknownCount; ++word) {
                const auto id = cursor.number<std::uint16_t>();
                category.unknown.push_back({.id = id, .cost = cursor.number<std::int16_t>(), .reading = {}});
            }
        }
        const auto wordCount = cursor.number<std::uint32_t>();
        words_.reserve(wordCount);
        for (std::uint32_t index = 0; index < wordCount; ++index) {
            words_.push_back(cursor.position());
            const std::string_view surface = cursor.text();
            cursor.take(sizeof(std::uint16_t) + sizeof(std::int16_t));
            cursor.text();
            longest_ = std::max(longest_, static_cast<std::size_t>(std::ranges::count_if(surface, startsLetter)));
        }
        if (!std::ranges::is_sorted(words_, {}, surfaceOf)) {
            throw SingError("the bundled Japanese readings are damaged");
        }
    }

    [[nodiscard]] std::string read(std::string_view text) const {
        const std::vector<std::string_view> letters = letterViews(text);
        const std::vector<std::string_view> categories =
            letters | std::views::transform([](std::string_view letter) { return categoryOf(codepointOf(letter)); }) |
            std::ranges::to<std::vector>();
        std::vector<std::size_t> runs(letters.size(), 1);
        for (std::size_t at = letters.size(); at-- > 1;) {
            if (categories[at - 1] == categories[at]) {
                runs[at - 1] = runs[at] + 1;
            }
        }
        std::vector<Node> nodes{Node{}};
        std::vector<std::vector<std::size_t>> ending(letters.size() + 1);
        ending.front().push_back(0);
        for (std::size_t start = 0; start < letters.size(); ++start) {
            if (ending[start].empty()) {
                continue;
            }
            for (const auto& [length, word] : candidates(text, letters, start, categories[start], runs[start])) {
                const std::size_t previous = std::ranges::min(ending[start], {}, [&](std::size_t node) {
                    return nodes[node].total + connection(nodes[node].id, word.id);
                });
                const std::size_t end = start + length;
                const char* first = letters[start].data();
                nodes.push_back({.end = end,
                                 .id = word.id,
                                 .total = nodes[previous].total + connection(nodes[previous].id, word.id) + word.cost,
                                 .previous = previous,
                                 .surface = {first, static_cast<std::size_t>(letters[end - 1].data() +
                                                                             letters[end - 1].size() - first)},
                                 .reading = word.reading});
                ending[end].push_back(nodes.size() - 1);
            }
        }
        if (letters.empty()) {
            return {};
        }
        std::optional<std::size_t> node = std::ranges::min(
            ending.back(), {}, [&](std::size_t last) { return nodes[last].total + connection(nodes[last].id, 0); });
        std::vector<std::size_t> path;
        for (; node && nodes[*node].previous; node = nodes[*node].previous) {
            path.push_back(*node);
        }
        std::string reading;
        for (const std::size_t step : path | std::views::reverse) {
            const Node& word = nodes[step];
            reading += word.reading.empty() ? asHiragana(word.surface) : std::string(word.reading);
        }
        return withVowelsHeld(reading);
    }

private:
    [[nodiscard]] std::int64_t connection(std::uint16_t previous, std::uint16_t next) const {
        std::int16_t cost = 0;
        std::memcpy(&cost, costs_ + ((previous + (static_cast<std::size_t>(size_) * next)) * sizeof(cost)),
                    sizeof(cost));
        return cost;
    }

    [[nodiscard]] Word wordAt(const char* record) const {
        Cursor cursor(std::string_view(record, static_cast<std::size_t>(bytes_.data() + bytes_.size() - record)));
        cursor.text();
        const auto id = cursor.number<std::uint16_t>();
        const auto cost = cursor.number<std::int16_t>();
        return {.id = id, .cost = cost, .reading = cursor.text()};
    }

    // The dictionary words that start at letter start, and the unknown words MeCab adds there for its category, whose
    // letters run on for run letters.
    [[nodiscard]] std::vector<std::pair<std::size_t, Word>> candidates(std::string_view text,
                                                                       const std::vector<std::string_view>& letters,
                                                                       std::size_t start, std::string_view name,
                                                                       std::size_t run) const {
        std::vector<std::pair<std::size_t, Word>> found;
        const auto offset = static_cast<std::size_t>(letters[start].data() - text.data());
        for (std::size_t length = 1; length <= std::min(longest_, letters.size() - start); ++length) {
            const std::string_view& last = letters[start + length - 1];
            const auto end = static_cast<std::size_t>(last.data() - text.data()) + last.size();
            for (const char* record :
                 std::ranges::equal_range(words_, text.substr(offset, end - offset), {}, surfaceOf)) {
                found.emplace_back(length, wordAt(record));
            }
        }
        const Category& category = categories_.at(name);
        if (!found.empty() && !category.invoke) {
            return found;
        }
        std::vector<std::size_t> lengths;
        if (category.group && run <= kMaxGroupedLetters) {
            lengths.push_back(run);
        }
        for (std::size_t length = 1; length <= std::min(category.length, run); ++length) {
            if (!std::ranges::contains(lengths, length)) {
                lengths.push_back(length);
            }
        }
        if (lengths.empty()) {
            lengths.push_back(1);
        }
        for (const std::size_t length : lengths) {
            for (const Word& word : category.unknown) {
                found.emplace_back(length, word);
            }
        }
        return found;
    }

    std::string_view bytes_;
    std::size_t size_ = 0;
    const char* costs_ = nullptr;
    std::unordered_map<std::string_view, Category> categories_;
    std::vector<const char*> words_;
    std::size_t longest_ = 0;
};

class Chinese {
public:
    explicit Chinese(const QByteArray& bytes) {
        for (const auto line :
             std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())) | std::views::split('\n')) {
            const std::string_view entry(line.begin(), line.end());
            const std::size_t tab = entry.find('\t');
            if (tab == std::string_view::npos) {
                continue;
            }
            const std::string key(entry.substr(0, tab));
            std::vector<std::string> syllables =
                entry.substr(tab + 1) | std::views::split(' ') |
                std::views::transform([](const auto& part) { return std::string(part.begin(), part.end()); }) |
                std::ranges::to<std::vector>();
            const std::size_t length = letterViews(key).size();
            if (length == 1) {
                characters_.emplace(key, std::move(syllables));
            } else {
                longest_ = std::max(longest_, length);
                phrases_.emplace(key, std::move(syllables));
            }
        }
    }

    [[nodiscard]] std::vector<std::string> read(const std::vector<std::string_view>& letters) const {
        std::vector<std::string> syllables;
        for (std::size_t at = 0; at < letters.size();) {
            std::size_t length = std::min(longest_, letters.size() - at);
            for (; length > 1; --length) {
                const auto phrase = letters | std::views::drop(at) | std::views::take(length) | std::views::join |
                                    std::ranges::to<std::string>();
                if (const auto found = phrases_.find(phrase); found != phrases_.end()) {
                    syllables.insert(syllables.end(), found->second.begin(), found->second.end());
                    break;
                }
            }
            if (length <= 1) {
                const auto found = characters_.find(std::string(letters[at]));
                syllables.push_back(found == characters_.end() ? std::string(letters[at]) : found->second.front());
                length = 1;
            }
            at += length;
        }
        return syllables;
    }

private:
    std::unordered_map<std::string, std::vector<std::string>> characters_;
    std::unordered_map<std::string, std::vector<std::string>> phrases_;
    std::size_t longest_ = 1;
};

const Japanese& japanese() {
    static const Japanese dictionary(bundledInPlace(":/readings/japanese.bin"));
    return dictionary;
}

const Chinese& chinese() {
    static const Chinese table(bundled(":/readings/chinese.txt", "Chinese"));
    return table;
}

template <typename Spell>
std::string spelledWords(std::string_view line, const Spell& spell) {
    std::string spelled;
    std::string_view word;
    const auto flush = [&] {
        spelled += spell(word);
        word = {};
    };
    for (const std::string_view letter : letterViews(line)) {
        if (isSpace(codepointOf(letter))) {
            flush();
            spelled += letter;
        } else {
            word = word.empty() ? letter : std::string_view(word.data(), word.size() + letter.size());
        }
    }
    flush();
    return spelled;
}

std::string spelledChineseLine(std::string_view line) {
    const std::vector<std::string_view> letters = letterViews(line);
    std::vector<std::string> syllables(letters.size());
    std::vector<std::size_t> run;
    const auto readRun = [&] {
        const std::vector<std::string> read =
            chinese().read(run | std::views::transform([&](std::size_t index) { return letters[index]; }) |
                           std::ranges::to<std::vector>());
        for (std::size_t index = 0; index < run.size(); ++index) {
            syllables[run[index]] = read[index];
        }
        run.clear();
    };
    for (std::size_t index = 0; index < letters.size(); ++index) {
        if (isHanLetter(letters[index])) {
            run.push_back(index);
        } else if (!isSpace(codepointOf(letters[index]))) {
            readRun();
        }
    }
    readRun();
    std::string spelled;
    bool parted = true;
    for (std::size_t index = 0; index < letters.size(); ++index) {
        if (isSpace(codepointOf(letters[index]))) {
            spelled += letters[index];
            parted = true;
            continue;
        }
        const bool han = !syllables[index].empty();
        const bool joinsBefore = !han && index > 0 && syllables[index - 1].empty() && !parted;
        if (!parted && !joinsBefore) {
            spelled += ' ';
        }
        spelled += han ? syllables[index] : std::string(letters[index]);
        parted = false;
    }
    return spelled;
}

}  // namespace

bool hasHan(std::string_view text) { return std::ranges::any_of(letterViews(text), isHanLetter); }

bool hasKana(std::string_view text) {
    return std::ranges::any_of(letterViews(text),
                               [](std::string_view letter) { return inRanges(codepointOf(letter), kKanaRanges); });
}

bool allHan(std::string_view text) { return !text.empty() && std::ranges::all_of(letterViews(text), isHanLetter); }

std::string withoutSymbols(std::string_view text) {
    return letterViews(text) |
           std::views::filter([](std::string_view letter) { return categoryOf(codepointOf(letter)) != "SYMBOL"; }) |
           std::views::join | std::ranges::to<std::string>();
}

std::vector<std::string> lettersOf(std::string_view text) {
    return letterViews(text) | std::ranges::to<std::vector<std::string>>();
}

std::string japaneseReading(std::string_view text) { return japanese().read(text); }

std::vector<std::string> japaneseSyllables(std::string_view word) { return syllablesOf(japaneseReading(word)); }

std::vector<std::string> pinyinOf(std::string_view text) { return chinese().read(letterViews(text)); }

std::string spelledLyrics(std::string_view text, std::string_view language) {
    if (language != "ja" && language != "zh") {
        return std::string(text);
    }
    std::string spelled;
    bool first = true;
    for (const auto part : text | std::views::split('\n')) {
        const std::string_view line(part.begin(), part.end());
        if (!first) {
            spelled += '\n';
        }
        first = false;
        const std::size_t opening = line.find_first_not_of(" \t\r");
        if (opening != std::string_view::npos && line[opening] == '[') {
            spelled += line;
        } else if (language == "ja") {
            // The singers sing a word of one kana syllable as written, so we spell it the same way.
            spelled += spelledWords(
                line, [](std::string_view word) { return romajiOf(word) ? asHiragana(word) : japaneseReading(word); });
        } else {
            spelled += spelledChineseLine(line);
        }
    }
    return spelled;
}

}  // namespace emerick::vocal
