#pragma once

#include "emerick/app/nav.hpp"
#include "emerick/app/project_controller.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/vocal/renders.hpp"

namespace emerick::vocal {

// The track param's vocal track, else the selected track when it is one, else the project's only vocal track.
[[nodiscard]] model::TrackId vocalTrack(const app::ProjectController& controller, const app::Nav& nav,
                                        const app::Json& params);

// The pitch offset edits, the pitch tool, lyric entry and playing a phrase, which the piano roll's vocal editor runs.
void registerEditorActions(app::Registry& registry, app::ProjectController& controller, app::Nav& nav,
                           Renders& renders);

}  // namespace emerick::vocal
