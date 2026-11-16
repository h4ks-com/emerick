#pragma once

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"

namespace emerick::drummer {

// A hit about to play, at its offset in the pattern's own bar, which the render stretches by stretch into the song.
struct Stroke {
    core::Ticks offset = 0;
    KitPiece piece = KitPiece::Kick;
    double velocity = 0.0;
    double stretch = 1.0;
};

struct Ghosts {
    int family = 0;
    std::vector<double> share;
    double velocity = 0.0;
};

// The 16th step of an offset in a bar; an early downbeat up to half a 16th before the bar line counts as step 0.
core::Ticks sixteenthStep(core::Ticks inBar);

// Eases a velocity above a knee toward the top of the MIDI range, so loud hits stay apart.
double softened(double velocity);

// The loudness and complexity one render plays its patterns at.
class Dynamics {
public:
    Dynamics(const Library& library, const Settings& settings);

    // The velocity a fill lands its crash and kick with.
    [[nodiscard]] double landing() const;

    // Adds the hits of a bar of a pattern, scaled to the loudness, with the hats or ride of timeFrom's bar when set.
    void strike(std::vector<Stroke>& strokes, std::size_t pattern, int barOfPattern,
                std::optional<std::size_t> timeFrom, double stretch);

    // Thins a groove bar's ghosts and hats or ride at low complexity, and adds its drummer's ghosts at high.
    void gate(std::vector<Stroke>& strokes, std::size_t pattern, double stretch);

private:
    double scale(std::size_t pattern);
    const Ghosts& ghostsOf(const Pattern& pattern);

    const Library* library_;
    double loudness_;
    double complexity_;
    std::vector<std::pair<std::size_t, double>> scales_;
    std::vector<Ghosts> ghosts_;
};

}  // namespace emerick::drummer
