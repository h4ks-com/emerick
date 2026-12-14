#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "emerick/engine/onsets.hpp"
#include "emerick/engine/warp.hpp"
#include "emerick/model/document.hpp"

namespace emerick::app {

inline constexpr double kDefaultOnsetSensitivity = 0.5;

// The onsets of an audio file and the stretch mode they suggest, or why the file could not be read.
struct AudioOnsets {
    std::vector<engine::Onset> onsets;
    engine::StretchMode recommended = engine::StretchMode::poly;
    double sampleRate = 0.0;
    std::string error;
};

// The engine's stretch mode for the model's, or nullopt for automatic, which the audio decides.
inline std::optional<engine::StretchMode> engineMode(model::StretchMode mode) {
    for (std::size_t index = 0; index < engine::kStretchModeIds.size(); ++index) {
        if (engine::kStretchModeIds[index] == model::stretchModeId(mode)) {
            return static_cast<engine::StretchMode>(index);
        }
    }
    return std::nullopt;
}

}  // namespace emerick::app
