#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "emerick/core/time.hpp"

namespace emerick::drummer {

inline constexpr core::Ticks kSixteenth = core::kTicksPerQuarter / 4;
inline constexpr int kMaxVelocity = 127;
// The library keeps ghost notes at or below this velocity, as tools/drummer/build_library.py writes them.
inline constexpr int kGhostMaxVelocity = 50;

// The library file names these by the text in kKitPieceNames, which tools/drummer/build_library.py shares.
enum class KitPiece : std::uint8_t {
    Kick,
    Snare,
    SnareGhost,
    SnareRim,
    SideStick,
    HiHatClosed,
    HiHatPedal,
    HiHatOpen,
    TomHigh,
    TomMid,
    TomFloor,
    Crash,
    Crash2,
    Ride,
    RideBell,
};

inline constexpr std::size_t kKitPieceCount = static_cast<std::size_t>(KitPiece::RideBell) + 1;

inline constexpr auto kKitPieceNames = std::to_array<std::string_view>(
    {"kick", "snare", "snare_ghost", "snare_rim", "side_stick", "hihat_closed", "hihat_pedal", "hihat_open", "tom_high",
     "tom_mid", "tom_floor", "crash", "crash2", "ride", "ride_bell"});
static_assert(kKitPieceNames.size() == kKitPieceCount);

inline constexpr auto kKitPieceTitles = std::to_array<std::string_view>(
    {"Kick", "Snare", "Ghost snare", "Rimshot", "Side stick", "Closed hi-hat", "Pedal hi-hat", "Open hi-hat",
     "High tom", "Mid tom", "Floor tom", "Crash", "Crash 2", "Ride", "Ride bell"});
static_assert(kKitPieceTitles.size() == kKitPieceCount);

// The primary styles of the Groove MIDI Dataset, named in the library file by the text in kStyleNames.
enum class Style : std::uint8_t {
    Afrobeat,
    Afrocuban,
    Blues,
    Country,
    Dance,
    Funk,
    Gospel,
    Highlife,
    Hiphop,
    Jazz,
    Latin,
    MiddleEastern,
    NewOrleans,
    Pop,
    Punk,
    Reggae,
    Rock,
    Soul,
};

inline constexpr std::size_t kStyleCount = static_cast<std::size_t>(Style::Soul) + 1;

inline constexpr auto kStyleNames = std::to_array<std::string_view>(
    {"afrobeat", "afrocuban", "blues", "country", "dance", "funk", "gospel", "highlife", "hiphop", "jazz", "latin",
     "middleeastern", "neworleans", "pop", "punk", "reggae", "rock", "soul"});
static_assert(kStyleNames.size() == kStyleCount);

inline constexpr auto kStyleTitles = std::to_array<std::string_view>(
    {"Afrobeat", "Afro-Cuban", "Blues", "Country", "Dance", "Funk", "Gospel", "Highlife", "Hip-hop", "Jazz", "Latin",
     "Middle Eastern", "New Orleans", "Pop", "Punk", "Reggae", "Rock", "Soul"});
static_assert(kStyleTitles.size() == kStyleCount);

// The piece a groove keeps time on; Other is a fill or a groove on the crash or the toms.
enum class RightHand : std::uint8_t { Hats, Ride, Other };

// At counts core::kTicksPerQuarter ticks from the start of bar 0, so the host plays it at any tempo.
struct DrumEvent {
    core::Ticks at = 0;
    KitPiece piece = KitPiece::Kick;
    std::uint8_t velocity = 0;
    bool operator==(const DrumEvent&) const = default;
};

constexpr std::size_t index(KitPiece piece) { return static_cast<std::size_t>(piece); }
constexpr std::size_t index(Style style) { return static_cast<std::size_t>(style); }

// True for the hats and the ride, which keep time, and false for the accents: kick, snares, toms and crashes.
bool keepsTime(KitPiece piece);

// True for the styles whose grooves put the snare on beats 2 and 4.
bool playsBackbeat(Style style);

std::optional<KitPiece> kitPieceNamed(std::string_view name);
std::optional<Style> styleNamed(std::string_view name);

// The styles closest to style in feel, closest first.
std::span<const Style> nearestStyles(Style style);

}  // namespace emerick::drummer
