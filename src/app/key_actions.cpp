#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <variant>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/app/path_access.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/engine/key_detection.hpp"
#include "emerick/engine/pitch.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

constexpr std::size_t kCandidates = 3;
constexpr double kConfidenceStep = 0.001;
constexpr int kDrumChannel = 10;

Json keysJson(const engine::PitchClassWeights& weights) {
    const std::vector<engine::KeyCandidate> keys = engine::rankKeys(weights, kCandidates);
    if (keys.empty()) {
        throw AppError("no pitched notes to read a key from");
    }
    const auto candidates = keys | std::views::transform([](const engine::KeyCandidate& key) {
                                const std::string mode = key.mode == engine::KeyMode::major ? "major" : "minor";
                                const std::string tonic = engine::pitchClassName(key.tonic);
                                return Json{{"key", tonic + " " + mode},
                                            {"tonic", tonic},
                                            {"mode", mode},
                                            {"confidence", rounded(key.confidence, kConfidenceStep)}};
                            }) |
                            std::ranges::to<Json::array_t>();
    return {{"message", std::format("{} ({:.2f})", candidates.front().at("key").get<std::string>(),
                                    candidates.front().at("confidence").get<double>())},
            {"keys", candidates}};
}

void addWeights(engine::PitchClassWeights& total, const engine::PitchClassWeights& more) {
    std::ranges::transform(total, more, total.begin(), std::plus{});
}

engine::PitchClassWeights chromaOfClip(const model::AudioClip& clip, const core::TempoMap& tempo,
                                       const std::filesystem::path& folder) {
    const std::filesystem::path file{clip.file};
    const AudioData audio = readAudio(file.is_absolute() ? file : folder / file);
    const auto frameOf = [&](core::Ticks ticks) {
        return static_cast<std::size_t>(tempo.ticksToFrames(ticks, audio.sampleRate));
    };
    const std::size_t length = audio.channels.empty() ? 0 : audio.channels.front().size();
    const std::size_t first = std::min(static_cast<std::size_t>(clip.sourceOffset), length);
    const std::size_t last = std::min(first + frameOf(clip.start + clip.length) - frameOf(clip.start), length);
    return engine::chromagram(audio.channels | std::views::transform([&](const std::vector<float>& channel) {
                                  return std::vector<float>(channel.begin() + static_cast<std::ptrdiff_t>(first),
                                                            channel.begin() + static_cast<std::ptrdiff_t>(last));
                              }) | std::ranges::to<std::vector>(),
                              audio.sampleRate);
}

Json audioKey(const ProjectController& controller, const Registry& registry, const Json& params) {
    const model::Project& project = controller.project();
    const core::TempoMap& tempo = project.document().tempo;
    if (params.contains("path")) {
        const AudioData audio = readAudio(registry.checkedPath(param<std::string>(params, "path"), PathAccess::Read));
        const double seconds =
            audio.channels.empty() ? 0 : static_cast<double>(audio.channels.front().size()) / audio.sampleRate;
        const double from = optionalParam<double>(params, "from").value_or(0);
        const double to = std::min(optionalParam<double>(params, "to").value_or(seconds), seconds);
        if (from < 0 || from >= to) {
            throw AppError(std::format("give from and to in seconds with 0 <= from < to <= {:.2f}", seconds));
        }
        const auto first = static_cast<std::ptrdiff_t>(std::lround(from * audio.sampleRate));
        const auto last = static_cast<std::ptrdiff_t>(std::lround(to * audio.sampleRate));
        return keysJson(
            engine::chromagram(audio.channels | std::views::transform([&](const std::vector<float>& channel) {
                                   return std::vector<float>(channel.begin() + first, channel.begin() + last);
                               }) | std::ranges::to<std::vector>(),
                               audio.sampleRate));
    }
    std::vector<const model::AudioClip*> clips;
    if (params.contains("clip")) {
        const std::optional<model::ClipRef> found = project.findClip(clipParam(project, params));
        const auto* audio = found ? std::get_if<model::AudioClip>(found->clip) : nullptr;
        if (audio == nullptr) {
            throw AppError("pass an audio clip, or use midi.detectKey for MIDI");
        }
        clips.push_back(audio);
    } else if (params.contains("track")) {
        for (const model::Clip& clip : model::findTrack(project.document(), trackParam(project, params))->clips) {
            if (const auto* audio = std::get_if<model::AudioClip>(&clip); audio != nullptr && !audio->muted) {
                clips.push_back(audio);
            }
        }
    } else {
        throw AppError("pass path, clip or track");
    }
    engine::PitchClassWeights total{};
    for (const model::AudioClip* clip : clips) {
        addWeights(total, chromaOfClip(*clip, tempo, controller.folder()));
    }
    return keysJson(total);
}

void addNoteWeights(engine::PitchClassWeights& total, const model::MidiClip& clip) {
    for (const model::Note& note : model::unrolled(clip).notes) {
        if (note.channel != kDrumChannel) {
            total.at(static_cast<std::size_t>(note.pitch) % engine::kPitchClasses) += static_cast<double>(note.length);
        }
    }
}

Json midiKey(const ProjectController& controller, const Nav& nav, const Json& params) {
    engine::PitchClassWeights total{};
    if (params.contains("track")) {
        const model::Project& project = controller.project();
        for (const model::Clip& clip : model::findTrack(project.document(), trackParam(project, params))->clips) {
            if (const auto* midi = std::get_if<model::MidiClip>(&clip); midi != nullptr && !midi->muted) {
                addNoteWeights(total, *midi);
            }
        }
    } else {
        addNoteWeights(total, midiClipOf(controller, targetClip(controller, nav, params)));
    }
    return keysJson(total);
}

}  // namespace

void registerKeyActions(Registry& registry, ProjectController& controller, Nav& nav) {
    registry.addAction(
        {.id = "audio.detectKey",
         .title = "Detect key of audio",
         .description =
             "Reads the key of a WAV or AIFF file (path, optionally from and to in seconds), of an audio clip, or of "
             "the unmuted audio clips of a track, and lists the three best candidates, best first, each with tonic, "
             "mode and a confidence from -1 to 1 (the correlation with a major or minor key profile). A close second "
             "is often the relative major or minor.",
         .aliases = {"find key", "what key", "key finder"},
         .keywords = {"chromagram", "scale", "tonality"},
         .category = "Analyze",
         .schema = {{"properties",
                     {{"path", {{"type", "string"}}},
                      {"clip", {{"type", "string"}}},
                      {"track", {{"type", "string"}}},
                      {"from", {{"type", "number"}}},
                      {"to", {{"type", "number"}}}}}},
         .run = [&controller, &registry](const Json& params) { return audioKey(controller, registry, params); },
         .notifies = true});
    registry.addAction(
        {.id = "midi.detectKey",
         .title = "Detect key of MIDI",
         .description =
             "Reads the key of a MIDI clip, or of the unmuted MIDI clips of a track, from how long each pitch class "
             "sounds, leaving out channel 10, and lists the three best candidates, best first, each with tonic, "
             "mode and a confidence from -1 to 1 (the correlation with a major or minor key profile).",
         .aliases = {"find key", "what key", "key finder"},
         .keywords = {"scale", "tonality"},
         .category = "MIDI",
         .schema = {{"properties", {{"clip", {{"type", "string"}}}, {"track", {{"type", "string"}}}}}},
         .run = [&controller, &nav](const Json& params) { return midiKey(controller, nav, params); },
         .notifies = true});
}

}  // namespace emerick::app
