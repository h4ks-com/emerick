#include "emerick/drummer/library.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"

namespace emerick::drummer {

namespace {

constexpr std::string_view kMagic = "EMDL";
constexpr int kFormatVersion = 3;
constexpr std::uint16_t kNoNext = 0xFFFF;
constexpr double kMaxScore = 255.0;

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] bool atEnd() const { return position_ == bytes_.size(); }

    std::uint8_t u8() {
        if (position_ >= bytes_.size()) {
            throw LibraryError("The drum library ends too early.");
        }
        return bytes_[position_++];
    }

    std::uint16_t u16() {
        const std::uint8_t low = u8();
        return static_cast<std::uint16_t>(low | (u8() << 8));
    }

    std::uint32_t u32() {
        const std::uint32_t low = u16();
        return low | (static_cast<std::uint32_t>(u16()) << 16);
    }

    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }

    std::string text() {
        std::string result(u8(), '\0');
        for (char& letter : result) {
            letter = static_cast<char>(u8());
        }
        return result;
    }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t position_ = 0;
};

template <typename Value>
std::vector<Value> nameTable(Reader& reader, std::optional<Value> (*named)(std::string_view)) {
    std::vector<Value> values(reader.u8());
    for (Value& value : values) {
        const std::string name = reader.text();
        const std::optional<Value> found = named(name);
        if (!found) {
            throw LibraryError("The drum library names an unknown kit piece or style: " + name + ".");
        }
        value = *found;
    }
    return values;
}

template <typename Value>
Value lookup(const std::vector<Value>& table, std::size_t at) {
    if (at >= table.size()) {
        throw LibraryError("The drum library refers past its name table.");
    }
    return table[at];
}

double score(Reader& reader) { return reader.u8() / kMaxScore; }

RightHand rightHand(Reader& reader) {
    const std::uint8_t hand = reader.u8();
    if (hand > static_cast<std::uint8_t>(RightHand::Other)) {
        throw LibraryError("The drum library has a pattern with an unknown right hand.");
    }
    return static_cast<RightHand>(hand);
}

void readRun(Reader& reader, const std::vector<KitPiece>& pieces, const std::vector<Style>& styles, Library& library) {
    const Style style = lookup(styles, reader.u8());
    const std::uint8_t kind = reader.u8();
    if (kind > static_cast<std::uint8_t>(PatternKind::Fill)) {
        throw LibraryError("The drum library has a pattern of an unknown kind.");
    }
    const core::Meter meter{.numerator = reader.u8(), .denominator = reader.u8()};
    if (meter.numerator == 0 || meter.denominator == 0) {
        throw LibraryError("The drum library has a run with no meter.");
    }
    const int bpm = reader.u16();
    const int family = reader.u16();
    const int session = reader.u16();
    const std::size_t barCount = reader.u16();
    if (barCount == 0) {
        throw LibraryError("The drum library has a run with no bars.");
    }
    const core::Ticks length = core::ticksPerBar(meter);
    const std::size_t firstBar = library.bars.size();
    for (std::size_t bar = 0; bar < barCount; ++bar) {
        std::vector<Hit> hits(reader.u16());
        for (Hit& hit : hits) {
            hit.offset = reader.i16();
            hit.piece = lookup(pieces, reader.u8());
            hit.velocity = reader.u8();
            if (hit.offset < -core::kTicksPerQuarter || hit.offset >= length) {
                throw LibraryError("The drum library has a hit outside its bar.");
            }
        }
        library.bars.push_back({std::move(hits)});
    }
    const std::size_t firstPattern = library.patterns.size();
    const std::size_t patternCount = reader.u16();
    for (std::size_t at = 0; at < patternCount; ++at) {
        const std::size_t start = reader.u16();
        const int bars = reader.u8();
        const std::uint16_t next = reader.u16();
        if (bars == 0 || start + static_cast<std::size_t>(bars) > barCount ||
            (next != kNoNext && next >= patternCount)) {
            throw LibraryError("The drum library has a pattern outside its run.");
        }
        library.patterns.push_back({.kind = static_cast<PatternKind>(kind),
                                    .style = style,
                                    .meter = meter,
                                    .bpm = bpm,
                                    .family = family,
                                    .session = session,
                                    .firstBar = firstBar + start,
                                    .bars = bars,
                                    .complexity = score(reader),
                                    .loudness = score(reader),
                                    .rightHand = rightHand(reader),
                                    .next = next == kNoNext ? std::nullopt : std::optional{firstPattern + next}});
    }
}

}  // namespace

Library parseLibrary(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes);
    for (const char letter : kMagic) {
        if (reader.u8() != static_cast<std::uint8_t>(letter)) {
            throw LibraryError("The file is no drum library.");
        }
    }
    if (reader.u16() != kFormatVersion) {
        throw LibraryError("The drum library has a format version this build cannot read.");
    }
    const std::vector<KitPiece> pieces = nameTable<KitPiece>(reader, &kitPieceNamed);
    const std::vector<Style> styles = nameTable<Style>(reader, &styleNamed);
    Library library;
    for (std::uint32_t run = reader.u32(); run > 0; --run) {
        readRun(reader, pieces, styles, library);
    }
    if (!reader.atEnd()) {
        throw LibraryError("The drum library has bytes past its last run.");
    }
    return library;
}

Library loadLibrary(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw LibraryError("Cannot open the drum library " + path.string() + ".");
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    return parseLibrary(bytes);
}

}  // namespace emerick::drummer
