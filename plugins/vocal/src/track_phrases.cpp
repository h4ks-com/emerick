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
#include "emerick/vocal/pitch_line.hpp"

namespace emerick::vocal {

namespace {

// The editor draws the pitch line from a point every 20 ms.
constexpr std::size_t kPitchStride = 4;
// We only draw a score phrase, so any rate does.
constexpr int kScoreSampleRate = 48000;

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
    return {.voice = track.data.value("voice", std::string{}),
            .language = track.data.value("language", std::string{}),
            .speaker = track.data.value("speaker", std::string{}),
            .expression = expressionFromJson(track.data.value("expression", app::Json::object()))};
}

app::Json settingsJson(const VocalSettings& settings) {
    app::Json json{{"voice", settings.voice}, {"language", settings.language}};
    if (!settings.speaker.empty()) {
        json["speaker"] = settings.speaker;
    }
    if (const app::Json expression = expressionJson(settings.expression, true); !expression.empty()) {
        json["expression"] = expression;
    }
    return json;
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
                                 const model::MidiClip played = model::unrolled(midi);
                                 for (const model::Note& note : played.notes) {
                                     const core::Ticks end = std::min(note.start + note.length, span);
                                     if (note.start >= span || end <= note.start) {
                                         continue;
                                     }
                                     const double start = tempo.ticksToSeconds(midi.start + note.start);
                                     notes.push_back({.start = start,
                                                      .length = tempo.ticksToSeconds(midi.start + end) - start,
                                                      .pitch = note.pitch,
                                                      .lyric = note.lyric,
                                                      .phonemes = spelledPhonemes(note.lyric)});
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
               timed.phrase.speaker = settings.speaker;
               timed.phrase.expression = settings.expression;
               timed.phrase.sampleRate = sampleRate;
               const core::Ticks endTick = tempo.secondsToTicks(timed.start + timed.phrase.length);
               return TrackPhrase{.phrase = std::move(timed.phrase),
                                  .start = timed.start,
                                  .startTick = tempo.secondsToTicks(timed.start),
                                  .endTick = endTick};
           }) |
           std::ranges::to<std::vector>();
}

app::Json phraseJson(const TrackPhrase& phrase, const std::vector<double>& line, const core::TempoMap& tempo) {
    const auto tickAt = [&](double seconds) { return tempo.secondsToTicks(phrase.start + seconds); };
    app::Json notes = app::Json::array();
    for (const SungNote& note : phrase.phrase.notes) {
        notes.push_back({{"tick", tickAt(note.start)},
                         {"length", tickAt(note.start + note.length) - tickAt(note.start)},
                         {"pitch", note.pitch},
                         {"lyric", note.lyric}});
    }
    app::Json segments = app::Json::array();
    app::Json segment = app::Json::array();
    for (std::size_t step = 0; step < line.size(); step += kPitchStride) {
        if (std::isfinite(line[step])) {
            segment.push_back({{"tick", tickAt(static_cast<double>(step) * kCurveStep)}, {"note", line[step]}});
        } else if (!segment.empty()) {
            segments.push_back(std::exchange(segment, app::Json::array()));
        }
    }
    if (!segment.empty()) {
        segments.push_back(std::move(segment));
    }
    return {{"start", phrase.startTick}, {"end", phrase.endTick}, {"notes", notes}, {"pitch", segments}};
}

app::Json scorePhrasesJson(const model::Track& track, const core::TempoMap& tempo) {
    return trackPhrases(track, tempo, kScoreSampleRate) | std::views::transform([&](const TrackPhrase& phrase) {
               return phraseJson(phrase, withPitchOffset(notePitchLine(phrase.phrase), phrase.phrase), tempo);
           }) |
           std::ranges::to<app::Json::array_t>();
}

}  // namespace emerick::vocal
