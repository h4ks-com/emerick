#pragma once

#include "emerick/core/time.hpp"

namespace emerick::app {

struct PositionRange {
    core::Ticks from = 0;
    core::Ticks to = 0;
};

}  // namespace emerick::app
