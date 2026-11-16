#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"

namespace emerick::drummer {

struct Candidate {
    std::size_t pattern = 0;
    double styleWeight = 1.0;
};

// The patterns of a kind in the meter, from the style and then from the nearest styles until there are enough; a
// meter no style plays takes 4/4 patterns.
std::vector<Candidate> candidatesFor(const Library& library, PatternKind kind, Style style, core::Meter meter);

// From 0 to 1, how near the pattern's scores lie to the complexity and loudness asked for.
double closeness(const Pattern& pattern, double complexity, double loudness);

// From 0 to 1, how near the pattern's source tempo lies to the song's.
double tempoFit(const Pattern& pattern, double bpm);

// The index the cumulative weights reach at unit times their sum, for a unit from 0 to 1. Throws
// std::invalid_argument for no weights.
std::size_t pickAt(std::span<const double> weights, double unit);

}  // namespace emerick::drummer
