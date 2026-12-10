#pragma once

#include <filesystem>
#include <memory>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// A singer for the DiffSinger voicebank in voiceFolder, which sings with the vocoder the voicebank holds in
// dsvocoder or the one its dsconfig.yaml names, installed in dependencyFolder under that name. It loads its models
// on the first phrase. The files its configs name may sit anywhere inside bankFolder, the folder of the whole
// voicebank, which is voiceFolder when empty. Throws SingError when voiceFolder holds no DiffSinger voicebank, its
// vocoder is missing, or a file it names lies outside bankFolder.
[[nodiscard]] std::unique_ptr<Singer> openDiffSinger(const std::filesystem::path& voiceFolder,
                                                     const std::filesystem::path& dependencyFolder,
                                                     const std::filesystem::path& bankFolder = {});

}  // namespace emerick::vocal
