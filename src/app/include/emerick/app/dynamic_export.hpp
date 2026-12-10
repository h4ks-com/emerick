#pragma once

#include "emerick/app/registry.hpp"

namespace emerick::app {

class ProjectController;

// Writes the dynamic song to params' folder as manifest.json and one FLAC per part and track, for the runtime's
// player.
Json exportDynamicSong(ProjectController& controller, const Registry& registry, const Json& params);

}  // namespace emerick::app
