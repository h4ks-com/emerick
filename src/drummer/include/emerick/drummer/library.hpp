#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"

namespace emerick::drummer {

// A hit's offset counts core::kTicksPerQuarter ticks from its bar line, and runs a little below zero when the
// drummer played the downbeat early.
struct Hit {
    core::Ticks offset = 0;
    KitPiece piece = KitPiece::Kick;
    std::uint8_t velocity = 0;
};

struct Bar {
    std::vector<Hit> hits;
};

enum class PatternKind : std::uint8_t { Beat, Fill };

// Bars [firstBar, firstBar + bars) of Library::bars, as one drummer played them in one recording (its family).
// Complexity and loudness run from 0 to 1 by rank within the patterns of the same kind, style and length.
struct Pattern {
    PatternKind kind = PatternKind::Beat;
    Style style = Style::Rock;
    core::Meter meter{};
    int bpm = 0;
    int family = 0;
    // The recording session the drummer played it in, which the fills that suit it share.
    int session = 0;
    std::size_t firstBar = 0;
    int bars = 1;
    double complexity = 0.0;
    double loudness = 0.0;
    RightHand rightHand = RightHand::Other;
    // The pattern the drummer played right after this one.
    std::optional<std::size_t> next = std::nullopt;
};

struct Library {
    std::vector<Bar> bars;
    std::vector<Pattern> patterns;
};

class LibraryError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Reads the format tools/drummer/README.md lays out and throws LibraryError on anything malformed.
Library parseLibrary(std::span<const std::uint8_t> bytes);
Library loadLibrary(const std::filesystem::path& path);

}  // namespace emerick::drummer
