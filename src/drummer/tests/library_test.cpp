#include "emerick/drummer/library.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <ranges>
#include <string_view>
#include <vector>

#include "emerick/drummer/kit.hpp"
#include "shipped_library.hpp"

using namespace emerick::drummer;

namespace {

class Bytes {
public:
    void u8(int value) { bytes_.push_back(static_cast<std::uint8_t>(value)); }
    void u16(int value) {
        u8(value & 0xFF);
        u8((value >> 8) & 0xFF);
    }
    void u32(int value) {
        u16(value & 0xFFFF);
        u16((value >> 16) & 0xFFFF);
    }
    void text(std::string_view value) {
        u8(static_cast<int>(value.size()));
        for (const char letter : value) {
            u8(letter);
        }
    }
    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const { return bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
};

// One 4/4 rock run of kicks, one pattern per bar.
std::vector<std::uint8_t> smallLibrary(int bars, int kickOffset) {
    Bytes out;
    for (const char letter : std::string_view{"EMDL"}) {
        out.u8(letter);
    }
    out.u16(3);
    out.u8(1);
    out.text("kick");
    out.u8(1);
    out.text("rock");
    out.u32(1);
    out.u8(0);
    out.u8(0);
    out.u8(4);
    out.u8(4);
    out.u16(120);
    out.u16(0);
    out.u16(5);
    out.u16(bars);
    for (int bar = 0; bar < bars; ++bar) {
        out.u16(1);
        out.u16(kickOffset);
        out.u8(0);
        out.u8(100);
    }
    out.u16(bars);
    for (int bar = 0; bar < bars; ++bar) {
        out.u16(bar);
        out.u8(1);
        out.u16(bar + 1 < bars ? bar + 1 : 0xFFFF);
        out.u8(128);
        out.u8(128);
        out.u8(1);
    }
    return out.bytes();
}

}  // namespace

TEST_CASE("the shipped library has 4/4 beats for every style and fills of one and two bars") {
    const Library& library = shippedLibrary();
    for (std::size_t style = 0; style < kStyleCount; ++style) {
        CAPTURE(kStyleNames.at(style));
        CHECK(std::ranges::any_of(library.patterns, [&](const Pattern& pattern) {
            return pattern.kind == PatternKind::Beat && index(pattern.style) == style &&
                   pattern.meter == emerick::core::Meter{};
        }));
    }
    for (const int bars : {1, 2}) {
        CHECK(std::ranges::any_of(library.patterns, [&](const Pattern& pattern) {
            return pattern.kind == PatternKind::Fill && pattern.bars == bars;
        }));
    }
}

TEST_CASE("every pattern of the shipped library lies within its bars and leads to one of its own family") {
    const Library& library = shippedLibrary();
    for (const Pattern& pattern : library.patterns) {
        REQUIRE(pattern.firstBar + static_cast<std::size_t>(pattern.bars) <= library.bars.size());
        REQUIRE(pattern.complexity >= 0.0);
        REQUIRE(pattern.complexity <= 1.0);
        if (pattern.next) {
            const Pattern& next = library.patterns.at(*pattern.next);
            REQUIRE(next.family == pattern.family);
            REQUIRE(next.bars == pattern.bars);
            REQUIRE(next.firstBar == pattern.firstBar + static_cast<std::size_t>(pattern.bars));
        }
    }
}

TEST_CASE("a small library reads its bars, patterns and the pattern each leads to") {
    const Library library = parseLibrary(smallLibrary(2, 0));
    REQUIRE(library.bars.size() == 2);
    REQUIRE(library.patterns.size() == 2);
    CHECK(library.patterns[0].next == 1);
    CHECK_FALSE(library.patterns[1].next);
    CHECK(library.patterns[1].firstBar == 1);
    CHECK(library.patterns[1].session == 5);
    CHECK(library.patterns[1].rightHand == RightHand::Ride);
}

TEST_CASE("a file that is no drum library is refused") {
    const std::vector<std::uint8_t> other{'M', 'T', 'h', 'd', 0, 0};
    CHECK_THROWS_AS(parseLibrary(other), LibraryError);
}

TEST_CASE("a drum library cut short anywhere is refused") {
    const std::vector<std::uint8_t> whole = smallLibrary(2, 0);
    for (std::size_t size = 0; size < whole.size(); ++size) {
        CAPTURE(size);
        CHECK_THROWS_AS(parseLibrary(std::span{whole}.first(size)), LibraryError);
    }
}

TEST_CASE("the shipped library cut in half is refused") {
    std::ifstream file(EMERICK_DRUMMER_LIBRARY, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    CHECK_THROWS_AS(parseLibrary(std::span{bytes}.first(bytes.size() / 2)), LibraryError);
}

TEST_CASE("a run with no bars is refused") { CHECK_THROWS_AS(parseLibrary(smallLibrary(0, 0)), LibraryError); }

TEST_CASE("a hit outside its bar is refused") {
    CHECK_THROWS_AS(parseLibrary(smallLibrary(1, 3840)), LibraryError);
    CHECK_THROWS_AS(parseLibrary(smallLibrary(1, 0x10000 - 2000)), LibraryError);
    CHECK_NOTHROW(parseLibrary(smallLibrary(1, 0x10000 - 120)));
}

namespace {

std::vector<std::uint8_t> velocitiesOf(const Library& library, KitPiece piece) {
    std::vector<std::uint8_t> velocities;
    for (const Bar& bar : library.bars) {
        for (const Hit& hit : bar.hits) {
            if (hit.piece == piece) {
                velocities.push_back(hit.velocity);
            }
        }
    }
    std::ranges::sort(velocities);
    return velocities;
}

}  // namespace

TEST_CASE("the shipped library plays kicks and snares above the hats and keeps ghost notes soft") {
    const Library& library = shippedLibrary();
    const auto median = [&](KitPiece piece) {
        const std::vector<std::uint8_t> velocities = velocitiesOf(library, piece);
        return velocities.at(velocities.size() / 2);
    };
    CHECK(median(KitPiece::Kick) > median(KitPiece::HiHatClosed));
    CHECK(median(KitPiece::Snare) > median(KitPiece::HiHatClosed));
    CHECK(velocitiesOf(library, KitPiece::SnareGhost).back() <= kGhostMaxVelocity);
}

TEST_CASE("every fill of the shipped library plays into the last half beat before the next downbeat") {
    const Library& library = shippedLibrary();
    for (const Pattern& pattern : library.patterns) {
        if (pattern.kind != PatternKind::Fill) {
            continue;
        }
        const Bar& last = library.bars.at(pattern.firstBar + static_cast<std::size_t>(pattern.bars) - 1);
        REQUIRE_FALSE(last.hits.empty());
        const emerick::core::Ticks beat = emerick::core::kTicksPerQuarter * 4 / pattern.meter.denominator;
        CHECK(std::ranges::max(last.hits, {}, &Hit::offset).offset >=
              emerick::core::ticksPerBar(pattern.meter) - (beat / 2));
    }
}

TEST_CASE("the shipped library sits closer to the grid than the raw recordings, which hit it one time in ten") {
    const Library& library = shippedLibrary();
    std::size_t near = 0;
    std::size_t hits = 0;
    for (const Bar& bar : library.bars) {
        for (const Hit& hit : bar.hits) {
            const auto straight = std::abs(hit.offset - (std::lround(static_cast<double>(hit.offset) / 240.0) * 240));
            const auto triplet = std::abs(hit.offset - (std::lround(static_cast<double>(hit.offset) / 320.0) * 320));
            near += std::min(straight, triplet) <= 5 ? 1U : 0U;
            ++hits;
        }
    }
    CHECK(static_cast<double>(near) / static_cast<double>(hits) > 0.2);
}

TEST_CASE("most beats of the shipped library keep time on the hats or the ride") {
    const Library& library = shippedLibrary();
    auto beats =
        library.patterns | std::views::filter([](const Pattern& pattern) { return pattern.kind == PatternKind::Beat; });
    const auto other =
        std::ranges::count_if(beats, [](const Pattern& pattern) { return pattern.rightHand == RightHand::Other; });
    CHECK(other * 20 < std::ranges::distance(beats));
}
