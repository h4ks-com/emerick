#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "emerick/app/project_controller.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/model/document.hpp"

namespace emerick::app {

// The document holds absolute paths in our bundled plugins' state, and project.json holds the ones inside the folder
// the bundle sits in relative to the bundle, so a project moved with its files still finds them. Only a self-contained
// project keeps the Arranger's embedded style in project.json.
model::Document withRelativePluginPaths(model::Document document, const std::filesystem::path& bundle);
model::Document withAbsolutePluginPaths(model::Document document, const std::filesystem::path& bundle);

// Points each plugin whose saved bundle is gone at the copy of that bundle shipped in the folder given, so a project
// saved by another build of the app still finds the plugins we bundle.
model::Document withShippedPlugins(model::Document document, const std::filesystem::path& shipped);

struct CollectedFiles {
    std::vector<std::string> copied;
    std::vector<std::string> missing;
};

// Copies every file the project names outside its bundle into the bundle, audio into audio/ and the rest into files/,
// and points the project at the copies as one undo step. Throws AppError when an agent may not read a file or write
// its copy.
CollectedFiles collectFiles(Registry& registry, ProjectController& controller);

}  // namespace emerick::app
