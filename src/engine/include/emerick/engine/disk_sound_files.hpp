#pragma once

#include <expected>
#include <filesystem>
#include <memory>
#include <string>

#include "emerick/engine/sound_files.hpp"

namespace emerick::engine {

// Reads every format libsndfile reads and writes takes as float WAV files.
class DiskSoundFiles final : public SoundFiles {
public:
    std::expected<std::unique_ptr<SoundReader>, std::string> open(const std::filesystem::path& path) override;
    std::expected<std::unique_ptr<SoundWriter>, std::string> create(const std::filesystem::path& path, int channels,
                                                                    double sampleRate) override;
};

}  // namespace emerick::engine
