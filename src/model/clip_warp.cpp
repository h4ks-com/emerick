#include "emerick/model/clip_warp.hpp"

#include <ranges>
#include <vector>

namespace emerick::model {

std::vector<core::WarpPoint> warpPoints(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate) {
    const double start = tempo.ticksToSeconds(clip.start);
    return clip.warp | std::views::transform([&](const WarpMarker& marker) {
               return core::WarpPoint{.source = marker.srcSec * sampleRate,
                                      .target = (tempo.ticksToSeconds(clip.start + marker.tick) - start) * sampleRate};
           }) |
           std::ranges::to<std::vector>();
}

core::Frames clipFrames(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate) {
    return tempo.ticksToFrames(clip.start + clip.length, sampleRate) - tempo.ticksToFrames(clip.start, sampleRate);
}

double timelineSeconds(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate, double srcSec) {
    const double start = tempo.ticksToSeconds(clip.start);
    if (clip.warp.empty()) {
        return start + srcSec - (static_cast<double>(clip.sourceOffset) / sampleRate);
    }
    return start + (core::targetAt(warpPoints(clip, tempo, sampleRate), srcSec * sampleRate) / sampleRate);
}

double warpedSourceSeconds(const AudioClip& clip, const core::TempoMap& tempo, double sampleRate, double seconds) {
    const double target = (seconds - tempo.ticksToSeconds(clip.start)) * sampleRate;
    return core::sourceAt(warpPoints(clip, tempo, sampleRate), target) / sampleRate;
}

}  // namespace emerick::model
