#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/app/path_access.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/warp_renders.hpp"
#include "emerick/engine/audio_analysis.hpp"
#include "emerick/engine/onsets.hpp"
#include "emerick/engine/resample.hpp"
#include "emerick/engine/tempo_detection.hpp"
#include "emerick/model/clip_warp.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

constexpr double kBpmStep = 0.1;
constexpr double kHundredths = 100;
constexpr long kWholeBpmReachHundredths = 15;
constexpr double kSecondsStep = 0.001;
constexpr double kMaxVelocity = 127;

std::string relationName(engine::TempoRelation relation) {
    switch (relation) {
        case engine::TempoRelation::best:
            return "best";
        case engine::TempoRelation::half:
            return "half";
        case engine::TempoRelation::twice:
            return "double";
        case engine::TempoRelation::other:
            return "other";
    }
    std::unreachable();
}

double appliedBpm(double bpm) {
    const double whole = std::round(bpm);
    return std::lround(std::abs(bpm - whole) * kHundredths) <= kWholeBpmReachHundredths ? whole
                                                                                        : rounded(bpm, kBpmStep);
}

Json tempoJson(const engine::TempoEstimate& estimate) {
    if (estimate.candidates.empty()) {
        throw AppError("no steady beat to read a tempo from");
    }
    const auto candidates = estimate.candidates | std::views::transform([](const engine::TempoCandidate& candidate) {
                                return Json{{"bpm", rounded(candidate.bpm, kBpmStep)},
                                            {"confidence", rounded(candidate.confidence, kConfidenceStep)},
                                            {"relation", relationName(candidate.relation)}};
                            }) |
                            std::ranges::to<Json::array_t>();
    const engine::TempoCandidate& best = estimate.candidates.front();
    std::string message = std::format("{:.1f} BPM, confidence {:.2f}", rounded(best.bpm, kBpmStep), best.confidence);
    for (const engine::TempoCandidate& candidate : estimate.candidates) {
        if (candidate.relation == engine::TempoRelation::half || candidate.relation == engine::TempoRelation::twice) {
            message += std::format(", or {:.1f} at {} time", rounded(candidate.bpm, kBpmStep),
                                   relationName(candidate.relation));
        }
    }
    Json result{{"bpm", rounded(best.bpm, kBpmStep)},
                {"confidence", rounded(best.confidence, kConfidenceStep)},
                {"candidates", candidates},
                {"message", message}};
    if (estimate.firstBeatSeconds) {
        result["firstBeatSec"] = rounded(*estimate.firstBeatSeconds, kSecondsStep);
    }
    return result;
}

struct TimelineAudio {
    AudioData audio;
    double firstClipSeconds = 0;
};

TimelineAudio timelineAudio(ProjectController& controller, const TrackAudioClips& target) {
    if (target.clips.empty()) {
        throw AppError("the track has no unmuted audio clips");
    }
    waitForRenders(controller, [&](const model::TrackId&, const model::ClipId& id) {
        return std::ranges::contains(target.clips, id, &model::AudioClip::id);
    });
    const core::TempoMap& tempo = controller.project().document().tempo;
    const double rate = controller.sampleRate();
    std::vector<float> mono;
    for (const model::AudioClip* clip : target.clips) {
        const std::optional<std::filesystem::path> render =
            controller.warpRenders().renderedFile(*clip, controller.folder());
        const AudioData file = readAudio(render.value_or(audioClipPath(*clip, controller.folder())));
        const AudioData atRate{.channels = {engine::resampled(engine::monoMix(file.channels),
                                                              static_cast<int>(std::lround(file.sampleRate)),
                                                              static_cast<int>(std::lround(rate)))},
                               .sampleRate = rate};
        const std::vector<float> played =
            sourceSpan(atRate, render ? 0 : clip->sourceOffset, model::clipFrames(*clip, tempo, rate)).front();
        const auto at = static_cast<std::size_t>(tempo.ticksToFrames(clip->start, rate));
        mono.resize(std::max(mono.size(), at + played.size()), 0.0F);
        const std::span<float> into = std::span(mono).subspan(at);
        std::ranges::transform(played, into, into.begin(), std::plus{});
    }
    return {
        .audio = {.channels = {std::move(mono)}, .sampleRate = rate},
        .firstClipSeconds = std::ranges::min(target.clips | std::views::transform([&](const model::AudioClip* clip) {
                                                 return tempo.ticksToSeconds(clip->start);
                                             }))};
}

Json audioTempo(ProjectController& controller, const Registry& registry, const Json& params) {
    model::Project& project = controller.project();
    Json sectionParams = params;
    AudioData audio;
    if (params.contains("path")) {
        audio = readAudio(registry.checkedPath(param<std::string>(params, "path"), PathAccess::Read));
    } else {
        TimelineAudio timeline = timelineAudio(controller, targetAudioClips(project, params, "midi.detectTempo"));
        audio = std::move(timeline.audio);
        if (!params.contains("from")) {
            sectionParams["from"] = timeline.firstClipSeconds;
        }
    }
    const AudioSection section = audioSection(audio, sectionParams);
    const engine::TempoEstimate estimate =
        engine::estimateTempo(engine::onsetStrength(section.audio.channels, section.audio.sampleRate, section.from));
    Json result = tempoJson(estimate);
    if (optionalParam<bool>(params, "apply").value_or(false)) {
        const double bpm = appliedBpm(estimate.candidates.front().bpm);
        project.setTempo(tempoFromParams({{"bpm", bpm}}, project.document().tempo));
        result["message"] =
            result.at("message").get<std::string>() + std::format(", project tempo set to {:g} BPM", bpm);
    }
    return result;
}

Json midiTempo(const ProjectController& controller, const Nav& nav, const Json& params) {
    const core::TempoMap& tempo = controller.project().document().tempo;
    std::vector<engine::Hit> hits;
    for (const model::MidiClip* clip : targetMidiClips(controller, nav, params)) {
        for (const model::Note& note : model::unrolled(*clip).notes) {
            hits.push_back(
                {.seconds = tempo.ticksToSeconds(clip->start + note.start), .weight = note.velocity / kMaxVelocity});
        }
    }
    if (hits.empty()) {
        throw AppError("no notes to read a tempo from");
    }
    return tempoJson(engine::estimateTempo(engine::strengthFromHits(hits)));
}

}  // namespace

void registerTempoActions(Registry& registry, ProjectController& controller, Nav& nav) {
    registry.addAction(
        {.id = "audio.detectTempo",
         .title = "Detect tempo of audio",
         .description = std::format(
             "Reads the tempo of a WAV or AIFF file, of an audio clip, or of the unmuted audio clips of a track as "
             "their warp plays them, optionally from and to in seconds of the file or the timeline, from the "
             "autocorrelation of its onset strength from {:g} to {:g} BPM. Returns bpm, confidence from 0 to 1, "
             "firstBeatSec (the beat nearest the first strong onset, in seconds of the file or the timeline) and up "
             "to five candidates ranked by confidence weighted toward {:g} BPM, each with a relation to the best: "
             "best, half, double or other. The best tempo's half and double are listed whenever the audio is long "
             "enough to measure them, since slow songs read as either. With apply true it also sets the project "
             "tempo to the best tempo, rounded to a whole BPM when it is within 0.15 BPM of one and to 0.1 BPM "
             "otherwise.",
             engine::kMinDetectedBpm, engine::kMaxDetectedBpm, engine::kTempoPriorBpm),
         .aliases = {"find tempo", "what tempo", "bpm finder"},
         .keywords = {"beat", "bpm", "onset"},
         .category = "Analyze",
         .schema = {{"properties",
                     {{"path", {{"type", "string"}}},
                      {"clip", {{"type", "string"}}},
                      {"track", {{"type", "string"}}},
                      {"from", {{"type", "number"}}},
                      {"to", {{"type", "number"}}},
                      {"apply", {{"type", "boolean"}}}}}},
         .run = [&controller, &registry](const Json& params) { return audioTempo(controller, registry, params); },
         .menus = {kFileMenu},
         .dialog =
             FileDialog{
                 .param = "path", .mode = FileDialogMode::Open, .nameFilter = "Audio files (*.wav *.aif *.aiff)"},
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "midi.detectTempo",
         .title = "Detect tempo of MIDI",
         .description =
             "Reads the tempo a MIDI clip, or the unmuted MIDI clips of a track, was played at from when its notes "
             "start on the timeline, weighted by velocity, and returns the same fields as audio.detectTempo. Use it "
             "on a part played without a click. Without clip or track it reads the selected MIDI clips, or else the "
             "clip open in the piano roll.",
         .aliases = {"find tempo", "what tempo", "bpm finder"},
         .keywords = {"beat", "bpm"},
         .category = "MIDI",
         .schema = {{"properties", {{"clip", {{"type", "string"}}}, {"track", {{"type", "string"}}}}}},
         .run = [&controller, &nav](const Json& params) { return midiTempo(controller, nav, params); },
         .menus = {kTrackMenu},
         .display = ResultDisplay::dialog});
}

}  // namespace emerick::app
