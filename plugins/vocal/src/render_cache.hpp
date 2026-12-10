#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// The sha256 of the name and size of every file in the folders and the text of their settings files, which changes
// when a voicebank or its vocoder changes on disk.
[[nodiscard]] std::string folderStamp(const std::vector<std::filesystem::path>& folders);

// The sha256 of the voice, the singer version and every field of the phrase, which names its render in the cache.
[[nodiscard]] std::string renderKey(std::string_view voice, std::string_view version, const Phrase& phrase);

// The mono float WAV of the render, which exists only once the render and its sidecar are complete.
[[nodiscard]] std::filesystem::path renderFile(const std::filesystem::path& folder, const std::string& key);

// Writes the render at sampleRate, resampled when the singer sang at another rate, and a JSON sidecar with its pitch
// line, phonemes and the words the singer guessed. Throws app::AppError when the folder takes no files.
void storeRender(const std::filesystem::path& folder, const std::string& key, const SungPhrase& sung, int sampleRate);

struct RenderDetails {
    std::vector<double> pitch;
    std::vector<PhonemeTiming> phonemes;
    std::vector<std::string> notices;
};

// The sidecar of a stored render, or nothing when there is none it can read.
[[nodiscard]] std::optional<RenderDetails> renderDetails(const std::filesystem::path& folder, const std::string& key);

}  // namespace emerick::vocal
