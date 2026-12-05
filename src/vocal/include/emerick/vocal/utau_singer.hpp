#pragma once

#include <filesystem>
#include <memory>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// A singer that sings with the samples of the UTAU voicebank in voiceFolder, resynthesized with the WORLD vocoder at
// the phrase's pitch line; throws SingError when the folder holds no usable oto.ini.
[[nodiscard]] std::unique_ptr<Singer> openUtauSinger(const std::filesystem::path& voiceFolder);

}  // namespace emerick::vocal
