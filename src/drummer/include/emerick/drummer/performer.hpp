#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"

namespace emerick::drummer {

struct PieceSetting {
    bool on = true;
    // Scales the piece's velocities.
    double level = 1.0;
    bool operator==(const PieceSetting&) const = default;
};

// Half plays grooves recorded near half the song's tempo stretched over two bars each, and Double plays grooves
// recorded near twice the tempo, two in a bar.
enum class TimeFeel : std::uint8_t { Normal, Half, Double };

// What one drummer region plays.
struct Settings {
    Style style = Style::Rock;
    double complexity = 0.5;
    double loudness = 0.5;
    // From 0, a fill only into the next region, to 1, a fill likely at the end of every 4 bars and busier fills.
    double fillAmount = 0.5;
    int fillBars = 1;
    // The piece the right hand keeps time on, or nullopt to take the one of the groove the drummer picks.
    std::optional<RightHand> rightHand;
    TimeFeel feel = TimeFeel::Normal;
    // On the 16th grid, as model::quantized takes it: 50 is straight, 66.7 a triplet feel and 75 dotted.
    double swing = 50.0;
    double humanize = 0.0;
    std::uint32_t seed = 1;
    std::array<PieceSetting, kKitPieceCount> pieces{};
    bool operator==(const Settings&) const = default;
};

// The bars one region walks, at the song's meter and tempo.
struct Song {
    int bars = 0;
    core::Meter meter{};
    double bpm = 120.0;
    // A region follows right after, so the last bars hold a fill that leads into it.
    bool fillIntoNext = false;
    // A region came right before, so the first downbeat lands a crash and a kick.
    bool afterRegion = false;
    bool operator==(const Song&) const = default;
};

struct PlayedBar {
    std::size_t pattern = 0;
    int barOfPattern = 0;
    // The bar after a fill lands a crash with a kick on its downbeat.
    bool crashOnDownbeat = false;
    // A fill bar plays the groove it replaces until the fill's first hit.
    std::optional<std::size_t> groove = std::nullopt;
    int grooveBar = 0;
    std::optional<std::size_t> grooveTimeFrom = std::nullopt;
    // A variation plays its accents over the hats or ride of this pattern's bar of the same index, so the right hand
    // keeps the groove's time.
    std::optional<std::size_t> timeFrom = std::nullopt;
    // The fill that ends an odd half-time region plays at the song's tempo in its last bar, so the walk ends with the
    // region.
    bool songTime = false;
};

struct Performance {
    std::vector<PlayedBar> bars;
    std::vector<DrumEvent> events;
};

// How many of the song's bars one walked bar spans in the feel.
double barsPerWalkedBar(TimeFeel feel);

// Plays the region's bars as one drummer: a 1 or 2 bar groove from one recording, repeated with a variation from the
// same recording at the end of every 4 bars, near the song's tempo and on one right hand, with fills from the same
// session laid over it at phrase ends and into the next region, and renders them. The same library, settings and song
// always give the same performance, and a longer region keeps the bars of a shorter one before its last phrase. Throws
// LibraryError when the library has no beats.
Performance perform(const Library& library, const Settings& settings, const Song& song);

}  // namespace emerick::drummer
