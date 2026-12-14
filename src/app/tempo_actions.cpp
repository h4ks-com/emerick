#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/app/path_access.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/engine/audio_analysis.hpp"
#include "emerick/engine/onsets.hpp"
#include "emerick/engine/tempo_detection.hpp"
#include "emerick/model/clip_warp.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

constexpr double kBpmStep = 0.1;
constexpr double kConfidenceStep = 0.001;
constexpr double kSecondsStep = 0.001;
constexpr double kMidiStrengthRate = 200;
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

Json tempoJson(const engine::TempoEstimate& estimate, double startSeconds) {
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
    std::string message = std::format("{:.1f} BPM ({:.2f})", rounded(best.bpm, kBpmStep), best.confidence);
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
        result["firstBeatSec"] = rounded(startSeconds + *estimate.firstBeatSeconds, kSecondsStep);
    }
    return result;
}

struct TimelineAudio {
    AudioData audio;
    double firstClipSeconds = 0;
};

// The clips mixed to mono where they play on the timeline, from its start.
TimelineAudio timelineAudio(const std::vector<const model::AudioClip*>& clips, const core::TempoMap& tempo,
                            const std::filesystem::path& folder) {
    if (clips.empty()) {
        throw AppError("the track has no unmuted audio clips");
    }
    std::vector<float> mono;
    double rate = 0;
    for (const model::AudioClip* clip : clips) {
        const AudioData file = readAudio(audioClipPath(*clip, folder));
        if (rate != 0 && file.sampleRate != rate) {
            throw AppError("the clips' files have different sample rates");
        }
        rate = file.sampleRate;
        const std::vector<float> source = engine::monoMix(file.channels);
        const auto at = static_cast<std::size_t>(tempo.ticksToFrames(clip->start, rate));
        const std::size_t first = std::min(static_cast<std::size_t>(clip->sourceOffset), source.size());
        const std::size_t last =
            std::min(first + static_cast<std::size_t>(model::clipFrames(*clip, tempo, rate)), source.size());
        mono.resize(std::max(mono.size(), at + last - first), 0.0F);
        const auto into = mono.begin() + static_cast<std::ptrdiff_t>(at);
        std::transform(source.begin() + static_cast<std::ptrdiff_t>(first),
                       source.begin() + static_cast<std::ptrdiff_t>(last), into, into, std::plus{});
    }
    return {.audio = {.channels = {std::move(mono)}, .sampleRate = rate},
            .firstClipSeconds = std::ranges::min(clips | std::views::transform([&](const model::AudioClip* clip) {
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
        TimelineAudio timeline = timelineAudio(targetAudioClips(project, params, "midi.detectTempo"),
                                               project.document().tempo, controller.folder());
        audio = std::move(timeline.audio);
        if (!params.contains("from")) {
            sectionParams["from"] = timeline.firstClipSeconds;
        }
    }
    const AudioSection section = audioSection(audio, sectionParams);
    const engine::OnsetStrength strength = engine::onsetStrength(section.audio.channels, section.audio.sampleRate);
    Json result = tempoJson(engine::estimateTempo(strength.values, strength.rate), section.from);
    if (optionalParam<bool>(params, "apply").value_or(false)) {
        project.setTempo(tempoFromParams({{"bpm", result.at("bpm")}}, project.document().tempo));
        result["message"] = result.at("message").get<std::string>() + ", set as the project tempo";
    }
    return result;
}

Json midiTempo(const ProjectController& controller, const Nav& nav, const Json& params) {
    const model::Project& project = controller.project();
    const std::vector<const model::MidiClip*> clips =
        params.contains("track") ? unmutedMidiClips(project, params)
                                 : std::vector{&midiClipOf(controller, targetClip(controller, nav, params))};
    const core::TempoMap& tempo = project.document().tempo;
    std::vector<std::pair<double, double>> hits;
    for (const model::MidiClip* clip : clips) {
        for (const model::Note& note : model::unrolled(*clip).notes) {
            hits.emplace_back(tempo.ticksToSeconds(clip->start + note.start), note.velocity / kMaxVelocity);
        }
    }
    if (hits.empty()) {
        throw AppError("no notes to read a tempo from");
    }
    const double start = std::ranges::min(hits | std::views::keys);
    std::vector<double> strength;
    for (const auto& [seconds, weight] : hits) {
        const double at = (seconds - start) * kMidiStrengthRate;
        const auto below = static_cast<std::size_t>(at);
        const double fraction = at - static_cast<double>(below);
        strength.resize(std::max(strength.size(), below + 2), 0.0);
        strength[below] += weight * (1 - fraction);
        strength[below + 1] += weight * fraction;
    }
    return tempoJson(engine::estimateTempo(strength, kMidiStrengthRate), start);
}

}  // namespace

void registerTempoActions(Registry& registry, ProjectController& controller, Nav& nav) {
    registry.addAction(
        {.id = "audio.detectTempo",
         .title = "Detect tempo of audio",
         .description =
             "Reads the tempo of a WAV or AIFF file, of an audio clip, or of the unmuted audio clips of a track, "
             "optionally from and to in seconds of the file or the timeline, from the autocorrelation of its onset "
             "strength from 40 to 240 BPM. Returns bpm, confidence from 0 to 1, firstBeatSec (the beat nearest the "
             "first strong onset, in seconds of the file or the timeline) and up to five candidates ranked by "
             "confidence weighted toward 120 BPM, each with a relation to the best: best, half, double or other. "
             "The best tempo's half and double are always listed when in range, since slow songs read as either. "
             "With apply true it also sets the project tempo to bpm.",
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
             "on a part played without a click.",
         .aliases = {"find tempo", "what tempo", "bpm finder"},
         .keywords = {"beat", "bpm"},
         .category = "MIDI",
         .schema = {{"properties", {{"clip", {{"type", "string"}}}, {"track", {{"type", "string"}}}}}},
         .run = [&controller, &nav](const Json& params) { return midiTempo(controller, nav, params); },
         .menus = {kTrackMenu},
         .display = ResultDisplay::dialog});
}

}  // namespace emerick::app
