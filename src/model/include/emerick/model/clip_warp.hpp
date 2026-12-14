#pragma once

#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/core/warp_map.hpp"
#include "emerick/model/document.hpp"

namespace emerick::model {

// The clip's markers as warp points over the clip's span on the timeline, in frames at sampleRate from the clip's
// start.
std::vector<core::WarpPoint> warpPoints(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate);
// The frames the clip spans on the timeline.
core::Frames clipFrames(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate);
// The second on the timeline at which the clip plays its file at srcSec, through its markers or, without any, from its
// source offset.
double timelineSeconds(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate, double srcSec);
// The second of its file a warped clip plays at the second of the timeline.
double warpedSourceSeconds(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate, double seconds);

}  // namespace emerick::model
