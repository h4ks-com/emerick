#include "emerick/drummer/drum_map.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "emerick/core/lookup.hpp"
#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"

namespace emerick::drummer {

namespace {

using enum KitPiece;

constexpr core::Ticks kNoteLength = core::kTicksPerQuarter / 8;

constexpr std::array<std::pair<KitPiece, std::uint8_t>, 13> kGeneralMidiNotes{{
    {Kick, 36},
    {Snare, 38},
    {SideStick, 37},
    {HiHatClosed, 42},
    {HiHatPedal, 44},
    {HiHatOpen, 46},
    {TomHigh, 48},
    {TomMid, 45},
    {TomFloor, 43},
    {Crash, 49},
    {Crash2, 57},
    {Ride, 51},
    {RideBell, 53},
}};

constexpr std::array<std::pair<KitPiece, KitPiece>, 10> kFallbacks{{
    {SnareGhost, Snare},
    {SnareRim, Snare},
    {SideStick, SnareRim},
    {HiHatPedal, HiHatClosed},
    {HiHatOpen, HiHatClosed},
    {TomMid, TomHigh},
    {TomFloor, TomMid},
    {Crash2, Crash},
    {Ride, HiHatClosed},
    {RideBell, Ride},
}};

std::optional<KitPiece> fallbackPiece(KitPiece piece) {
    const auto* const entry = core::findEntry(kFallbacks, piece, &std::pair<KitPiece, KitPiece>::first);
    return entry != nullptr ? std::optional{entry->second} : std::nullopt;
}

}  // namespace

DrumMap generalMidiMap() {
    DrumMap map;
    for (const auto& [piece, note] : kGeneralMidiNotes) {
        map.notes.at(index(piece)) = note;
    }
    return map;
}

std::optional<std::uint8_t> noteFor(const DrumMap& map, KitPiece piece) {
    std::optional<KitPiece> current = piece;
    for (std::size_t step = 0; current && step < kKitPieceCount; ++step) {
        if (const std::optional<std::uint8_t> note = map.notes.at(index(*current))) {
            return note;
        }
        current = fallbackPiece(*current);
    }
    return std::nullopt;
}

std::vector<DrumNote> toNotes(std::span<const DrumEvent> events, const DrumMap& map) {
    std::array<std::optional<std::uint8_t>, kKitPieceCount> resolved{};
    for (std::size_t piece = 0; piece < kKitPieceCount; ++piece) {
        resolved.at(piece) = noteFor(map, static_cast<KitPiece>(piece));
    }
    return events |
           std::views::filter([&](const DrumEvent& event) { return resolved.at(index(event.piece)).has_value(); }) |
           std::views::transform([&](const DrumEvent& event) {
               return DrumNote{.at = event.at,
                               .length = kNoteLength,
                               .channel = map.channel,
                               .note = resolved.at(index(event.piece)).value(),
                               .velocity = event.velocity};
           }) |
           std::ranges::to<std::vector>();
}

}  // namespace emerick::drummer
