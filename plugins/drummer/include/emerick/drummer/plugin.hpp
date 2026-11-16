#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "emerick/app/nav.hpp"
#include "emerick/app/project_controller.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/core/time.hpp"
#include "emerick/drummer/drum_map.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/region.hpp"
#include "emerick/model/document.hpp"

namespace emerick::drummer {

inline constexpr const char* kDrummerKind = "drummer";

// The drummer of every Drummer track: it renders a track's regions from the project whenever the engine or a render
// asks for the track, keeping each region's walk while the region's walk stays the same. Any thread.
class Drummer {
public:
    // The performance the track's regions play, as General MIDI drum notes for its Drummer device.
    [[nodiscard]] std::vector<DrumNote> notes(const model::Track& track, const core::TempoMap& tempo);
    // The pattern library in the Drummer bundle, or null when the bundle has none it can read.
    [[nodiscard]] const Library* library(const std::filesystem::path& bundle);

private:
    std::mutex mutex_;
    std::map<std::filesystem::path, std::optional<Library>> libraries_;
    WalkCache walks_;
};

// Adds the Drummer track type, whose regions the returned drummer plays, and the actions that add a drummer, edit its
// regions and turn them into MIDI.
std::unique_ptr<Drummer> registerWith(app::Registry& registry, app::ProjectController& controller, app::Nav& nav);

}  // namespace emerick::drummer
