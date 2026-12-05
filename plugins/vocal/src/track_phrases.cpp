#include "emerick/vocal/track_phrases.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/core/overloaded.hpp"
#include "emerick/model/midi_notes.hpp"
#include "emerick/vocal/phrases.hpp"

namespace emerick::vocal {

namespace {

struct ClipCurve {
    core::Ticks start = 0;
    core::Ticks end = 0;
    std::vector<PitchPoint> points;
};

std::vector<double> pitchOffset(const std::vector<ClipCurve>& curves, const TimedPhrase& timed,
                                const core::TempoMap& tempo) {
    const auto steps = static_cast<std::size_t>(std::round(timed.phrase.length / kCurveStep));
    std::vector<double> offset(steps, 0.0);
    for (std::size_t step = 0; step < steps; ++step) {
        const core::Ticks tick = tempo.secondsToTicks(timed.start + static_cast<double>(step) * kCurveStep);
        const auto curve =
            std::ranges::find_if(curves, [&](const ClipCurve& clip) { return tick >= clip.start && tick < clip.end; });
        if (curve != curves.end()) {
            offset[step] = centsAt(curve->points, tick - curve->start);
        }
    }
    if (std::ranges::all_of(offset, [](double cents) { return cents == 0.0; })) {
        offset.clear();
    }
    return offset;
}

}  // namespace

VocalSettings settingsOf(const model::Track& track) {
    if (!track.data.is_object()) {
        return {};
    }
    return {.voice = track.data.value("voice", std::string{}), .language = track.data.value("language", std::string{})};
}

app::Json settingsJson(const VocalSettings& settings) {
    return {{"voice", settings.voice}, {"language", settings.language}};
}

std::vector<PitchPoint> pitchPointsOf(const model::MidiClip& clip) {
    if (!clip.data.is_object() || !clip.data.contains("pitchOffset") || !clip.data.at("pitchOffset").is_array()) {
        return {};
    }
    std::vector<PitchPoint> points;
    for (const app::Json& point : clip.data.at("pitchOffset")) {
        if (point.is_object() && point.value("tick", app::Json{}).is_number() &&
            point.value("cents", app::Json{}).is_number()) {
            points.push_back({.tick = point.at("tick").get<core::Ticks>(), .cents = point.at("cents").get<double>()});
        }
    }
    std::ranges::stable_sort(points, {}, &PitchPoint::tick);
    return points;
}

app::Json pitchPointsJson(const std::vector<PitchPoint>& points) {
    return points | std::views::transform([](const PitchPoint& point) {
               return app::Json{{"tick", point.tick}, {"cents", point.cents}};
           }) |
           std::ranges::to<app::Json::array_t>();
}

double centsAt(const std::vector<PitchPoint>& points, core::Ticks tick) {
    if (points.empty()) {
        return 0.0;
    }
    const auto after = std::ranges::upper_bound(points, tick, {}, &PitchPoint::tick);
    if (after == points.begin()) {
        return points.front().cents;
    }
    if (after == points.end()) {
        return points.back().cents;
    }
    const PitchPoint& before = *std::prev(after);
    const double progress = static_cast<double>(tick - before.tick) / static_cast<double>(after->tick - before.tick);
    return before.cents + (after->cents - before.cents) * progress;
}

std::vector<TrackPhrase> trackPhrases(const model::Track& track, const core::TempoMap& tempo, int sampleRate) {
    std::vector<SungNote> notes;
    std::vector<ClipCurve> curves;
    for (const model::Clip& clip : track.clips) {
        std::visit(
            core::Overloaded{[](const model::AudioClip&) {},
                             [&](const model::MidiClip& midi) {
                                 if (midi.muted) {
                                     return;
                                 }
                                 const core::Ticks span = model::clipSpan(midi);
                                 for (const model::Note& note : model::unrolled(midi).notes) {
                                     const core::Ticks end = std::min(note.start + note.length, span);
                                     if (note.start >= span || end <= note.start) {
                                         continue;
                                     }
                                     const double start = tempo.ticksToSeconds(midi.start + note.start);
                                     notes.push_back({.start = start,
                                                      .length = tempo.ticksToSeconds(midi.start + end) - start,
                                                      .pitch = note.pitch,
                                                      .lyric = note.lyric,
                                                      .phonemes = {}});
                                 }
                                 if (std::vector<PitchPoint> points = pitchPointsOf(midi); !points.empty()) {
                                     curves.push_back(
                                         {.start = midi.start, .end = midi.start + span, .points = std::move(points)});
                                 }
                             }},
            clip);
    }
    const VocalSettings settings = settingsOf(track);
    return splitPhrases(std::move(notes)) | std::views::transform([&](TimedPhrase& timed) {
               timed.phrase.pitchOffset = curves.empty() ? std::vector<double>{} : pitchOffset(curves, timed, tempo);
               timed.phrase.language = settings.language;
               timed.phrase.sampleRate = sampleRate;
               const core::Ticks endTick = tempo.secondsToTicks(timed.start + timed.phrase.length);
               return TrackPhrase{.phrase = std::move(timed.phrase),
                                  .start = timed.start,
                                  .startTick = tempo.secondsToTicks(timed.start),
                                  .endTick = endTick};
           }) |
           std::ranges::to<std::vector>();
}

}  // namespace emerick::vocal
