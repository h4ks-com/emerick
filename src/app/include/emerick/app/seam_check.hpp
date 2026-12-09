#pragma once

#include <vector>

#include "emerick/app/registry.hpp"
#include "emerick/model/document.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

class ProjectController;

// A click issue for each seam of the dynamic song whose render steps from one sample to the next far above the steps
// around it. The seams are each loop's own wrap and each trigger's jump from the end of a part it leaves.
std::vector<model::PartIssue> seamClicks(ProjectController& controller, const Registry& registry,
                                         const model::Document& document);

}  // namespace emerick::app
