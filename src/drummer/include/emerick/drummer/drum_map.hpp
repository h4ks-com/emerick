#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"

namespace emerick::drummer {

// Channels count from 1, as core::midi::statusFor takes them.
struct DrumMap {
    int channel = 10;
    std::array<std::optional<std::uint8_t>, kKitPieceCount> notes{};
};

struct DrumNote {
    core::Ticks at = 0;
    core::Ticks length = 0;
    int channel = 10;
    std::uint8_t note = 0;
    std::uint8_t velocity = 0;
    bool operator==(const DrumNote&) const = default;
};

DrumMap generalMidiMap();

// The note map plays for piece, through the pieces a kit plays in place of one it lacks, or none.
std::optional<std::uint8_t> noteFor(const DrumMap& map, KitPiece piece);

std::vector<DrumNote> toNotes(std::span<const DrumEvent> events, const DrumMap& map);

}  // namespace emerick::drummer
