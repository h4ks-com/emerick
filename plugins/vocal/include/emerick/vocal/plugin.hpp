#pragma once

#include <QString>
#include <filesystem>
#include <memory>

#include "emerick/app/nav.hpp"
#include "emerick/app/project_controller.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/app/voices.hpp"
#include "emerick/vocal/renders.hpp"

namespace emerick::vocal {

inline constexpr const char* kVocalKind = "vocal";

// vocal in the --profile folder, else in the app's cache folder.
[[nodiscard]] std::filesystem::path cacheFolder(const QString& profileFolder);

// Opens the UTAU or DiffSinger singer of a voice installed in voicesFolder.
[[nodiscard]] SingerFactory installedSingers(const std::filesystem::path& voicesFolder);

// Adds the Vocal track type, which sings its notes' lyrics with the voices installed in voices, the actions that set
// its voice and pitch offsets and report its renders, and the returned renders, which keep them in cache.
std::unique_ptr<Renders> registerWith(app::Registry& registry, app::ProjectController& controller, app::Nav& nav,
                                      const app::Voices& voices, SingerFactory factory,
                                      const std::filesystem::path& cache);

}  // namespace emerick::vocal
