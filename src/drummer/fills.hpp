#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"
#include "selection.hpp"

namespace emerick::drummer {

// The fill pattern that starts at each bar of the region, if any: one leading into the next region, and more at the
// ends of phrases as the fill amount grows, preferring fills the groove's drummer played in the same session and near
// the song's tempo. Fills draw from their own seeded engine in bar order, so a longer region keeps the fills of a
// shorter one before its end.
std::vector<std::optional<std::size_t>> placeFills(const Library& library, std::span<const Candidate> fills,
                                                   const Settings& settings, const Song& song, const Pattern& groove);

}  // namespace emerick::drummer
