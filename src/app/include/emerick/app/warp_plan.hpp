#pragma once

#include <optional>
#include <string>
#include <vector>

#include "emerick/app/warp_renders.hpp"
#include "emerick/core/time.hpp"
#include "emerick/model/document.hpp"

namespace emerick::app {

// Stretches outside this range likely smear or flutter.
inline constexpr double kMinCleanRatio = 0.75;
inline constexpr double kMaxCleanRatio = 1.33;

// An onset of a clip's file that plays inside the clip, where it plays now. Its id comes from where it sits in the
// file, so the same analysis gives the same ids.
struct ClipOnset {
    std::string id;
    double srcSec = 0.0;
    double timelineSec = 0.0;
    core::Ticks tick = 0;
    double strength = 0.0;
    double confidence = 0.0;
    std::optional<double> pitchHz;
};

std::string onsetId(double srcSec);
std::vector<ClipOnset> clipOnsets(const model::AudioClip& clip, const AudioOnsets& analysis,
                                  const core::TempoMap& tempo, double sampleRate);

struct Grid {
    core::Ticks step = 0;
    double swing = 50.0;
};

// How far seconds on the timeline lies from the nearest grid line, in ms, early when negative.
double gridOffsetMs(double seconds, const Grid& grid, const core::TempoMap& tempo);

struct MarkerMove {
    std::string id;
    double srcSec = 0.0;
    core::Ticks from = 0;
    core::Ticks to = 0;
};

struct SegmentRatio {
    std::string from;
    std::string to;
    double ratio = 1.0;
};

// The markers an edit leaves on the clip, ticks from the clip start, with the moves it makes, the stretch of every
// segment between markers and the warnings to show.
struct WarpPlan {
    std::vector<model::WarpMarker> markers;
    std::vector<MarkerMove> moves;
    std::vector<SegmentRatio> ratios;
    std::vector<std::string> warnings;
};

struct QuantizeOptions {
    Grid grid;
    double strength = 0.7;
    std::optional<double> windowMs;
};

// A marker on every onset, moved toward the grid by strength when it lies within the window. Markers away from the
// onsets stay where they play.
WarpPlan planQuantize(const model::AudioClip& clip, const std::vector<ClipOnset>& onsets, const core::TempoMap& tempo,
                      const QuantizeOptions& options);
// A marker on every onset, moved onto the nearest reference onset within windowMs on the timeline.
WarpPlan planAlign(const model::AudioClip& clip, const std::vector<ClipOnset>& onsets,
                   const std::vector<ClipOnset>& reference, const core::TempoMap& tempo, double windowMs);

// What a warp did to a clip, measured on the clip as it played before and on its render, both starting at startSec on
// the timeline: the mean distance of the onsets from the grid, the median pitch change of the notes found in both,
// the change of the attacks' rise over the notes' body and of the level.
struct WarpComparison {
    std::size_t onsetsBefore = 0;
    std::size_t onsetsAfter = 0;
    double timingBeforeMs = 0.0;
    double timingAfterMs = 0.0;
    std::optional<double> pitchDriftCents;
    double sharpnessChangeDb = 0.0;
    double levelChangeDb = 0.0;
};

WarpComparison compareWarp(const engine::Channels& before, const engine::Channels& after, double sampleRate,
                           double startSec, const Grid& grid, const core::TempoMap& tempo);

}  // namespace emerick::app
