#pragma once

#include <filesystem>
#include <memory>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// A singer for the DiffSinger voicebank in voiceFolder, which sings with the vocoder the voicebank holds in
// dsvocoder or the one its dsconfig.yaml names, installed in dependencyFolder under that name. It loads its models
// on the first phrase. Throws SingError when voiceFolder holds no DiffSinger voicebank or its vocoder is missing.
[[nodiscard]] std::unique_ptr<Singer> openDiffSinger(const std::filesystem::path& voiceFolder,
                                                     const std::filesystem::path& dependencyFolder);

}  // namespace emerick::vocal
