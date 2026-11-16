#pragma once

#include <random>

namespace emerick::core {

// We draw by hand because the std distributions give other numbers on each standard library.

// From 0 to 1, both included.
inline double randomUnit(std::mt19937& random) {
    return static_cast<double>(random()) / static_cast<double>(std::mt19937::max());
}

// From -1 to 1, small values more often than large, as the sum of three uniform draws.
inline double randomSpread(std::mt19937& random) {
    const double first = randomUnit(random);
    const double second = randomUnit(random);
    const double third = randomUnit(random);
    return (first + second + third) * (2.0 / 3.0) - 1.0;
}

}  // namespace emerick::core
