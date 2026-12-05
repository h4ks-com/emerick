#pragma once

#include <memory>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// A singer that hums a soft vowel along the phrase's pitch line at once, so a phrase plays the moment it is written.
[[nodiscard]] std::unique_ptr<Singer> guideSinger();

}  // namespace emerick::vocal
