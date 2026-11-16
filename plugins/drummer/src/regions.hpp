#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "emerick/app/nav.hpp"
#include "emerick/app/project_controller.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/drummer/device.hpp"
#include "emerick/drummer/performer.hpp"
#include "emerick/drummer/region.hpp"
#include "emerick/model/document.hpp"

namespace emerick::drummer {

inline constexpr const char* kDrummerIcon = "metronome";

bool playsDrummer(const model::Track& track);

// A region's own seed, or for a region drawn with no settings yet, one its clip id gives, so it still plays its own
// performance.
std::uint32_t seedOf(const model::ClipId& id);
std::uint32_t freshSeed();

// A MIDI clip on a drummer track is a region while it holds region settings or no notes and no events; any other
// MIDI clip, such as a region turned into MIDI, plays its own notes.
bool isRegion(const model::MidiClip& clip);

// What a clip of a drummer track plays: a region, a MIDI clip as a region the drummer leaves to its notes but counts as
// a neighbor, or nullopt for an audio clip or a muted one.
std::optional<Region> regionOf(const model::Clip& clip);

// What the clips of a drummer track play, as regionOf gives it.
std::vector<Region> regionsOf(const model::Track& track);

struct RegionRef {
    model::TrackId track;
    model::ClipId clip;
};

// The regions the clip param names, or the selected clips that are regions of a drummer track.
std::vector<RegionRef> regionsIn(const app::ProjectController& controller, const app::Nav& nav,
                                 const app::Json& params);
// As regionsIn, and throws AppError when there is none.
std::vector<RegionRef> targetRegions(const app::ProjectController& controller, const app::Nav& nav,
                                     const app::Json& params);

// The settings of the region, as its clip holds them.
Settings regionSettings(const model::Document& document, const RegionRef& region);

// Runs edit on the region's settings and writes them back into its clip.
void editRegion(app::ProjectController& controller, const RegionRef& region, const std::string& name,
                const std::function<void(Settings&)>& edit);

// Applies the settings params name to settings, and throws AppError for a value out of range or a name no choice has.
void applyParams(Settings& settings, const app::Json& params);

// A new region with a fresh seed, of bars bars from at.
model::MidiClip newRegion(core::Ticks at, int bars, core::Meter meter);

}  // namespace emerick::drummer
