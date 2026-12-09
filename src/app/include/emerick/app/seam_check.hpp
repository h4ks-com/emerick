#pragma once

#include <vector>

#include "emerick/app/registry.hpp"
#include "emerick/app/stem_export.hpp"
#include "emerick/engine/engine.hpp"
#include "emerick/model/document.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

class ProjectController;

// Renders frames of the mix offline from the start of the part start, which plays as part.play starts it while stopped.
void renderFromPart(ProjectController& controller, const Registry& registry, const model::Document& document,
                    const model::Marker& start, engine::Frames frames, OfflineRender::Cue cue,
                    const OfflineRender::ChunkSink& sink);

// A click issue for each seam of the dynamic song whose render steps from one sample to the next far above the steps
// around it. The seams are each loop's own wrap and each trigger's jump from the end of a part it leaves.
std::vector<model::PartIssue> seamClicks(ProjectController& controller, const Registry& registry,
                                         const model::Document& document);

}  // namespace emerick::app
