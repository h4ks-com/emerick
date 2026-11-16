#pragma once

#include <span>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"

namespace emerick::drummer {

// The hits of the played bars in the meter, with the settings' swing, humanize and piece levels, so a change to those
// alone renders again without a new walk. A pattern shorter than the meter's bar plays again to fill it, and a longer
// one is cut.
std::vector<DrumEvent> render(const Library& library, std::span<const PlayedBar> played, const Settings& settings,
                              core::Meter meter);

}  // namespace emerick::drummer
