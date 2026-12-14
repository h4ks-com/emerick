#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <ranges>
#include <string>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/audio_file.hpp"
#include "emerick/app/note_edit.hpp"
#include "emerick/app/path_access.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/engine/key_detection.hpp"
#include "emerick/engine/pitch.hpp"
#include "emerick/model/clip_warp.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::app {

namespace {

constexpr std::size_t kCandidates = 3;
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
    return {{"message",
             std::format("{} ({:.2f})", candidates.front().at("key").get<std::string>(), keys.front().confidence)},
            {"keys", candidates}};
}

void addWeights(engine::PitchClassWeights& total, const engine::PitchClassWeights& more) {
    std::ranges::transform(total, more, total.begin(), std::plus{});
}

engine::PitchClassWeights chromaOfClip(const model::AudioClip& clip, const core::TempoMap& tempo,
                                       const std::filesystem::path& folder) {
    const AudioData audio = readAudio(audioClipPath(clip, folder));
    return engine::chromagram(sourceSpan(audio, clip.sourceOffset, model::clipFrames(clip, tempo, audio.sampleRate)),
                              audio.sampleRate);
}

Json audioKey(const ProjectController& controller, const Registry& registry, const Json& params) {
    const model::Project& project = controller.project();
    const core::TempoMap& tempo = project.document().tempo;
    if (params.contains("path")) {
        const AudioData audio = readAudio(registry.checkedPath(param<std::string>(params, "path"), PathAccess::Read));
        return keysJson(engine::chromagram(audioSection(audio, params).audio.channels, audio.sampleRate));
    }
    engine::PitchClassWeights total{};
    for (const model::AudioClip* clip : targetAudioClips(project, params, "midi.detectKey").clips) {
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
    for (const model::MidiClip* clip : targetMidiClips(controller, nav, params)) {
        addNoteWeights(total, *clip);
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
         .menus = {kFileMenu},
         .dialog =
             FileDialog{
                 .param = "path", .mode = FileDialogMode::Open, .nameFilter = "Audio files (*.wav *.aif *.aiff)"},
         .display = ResultDisplay::dialog});
    registry.addAction(
        {.id = "midi.detectKey",
         .title = "Detect key of MIDI",
         .description =
             "Reads the key of a MIDI clip, or of the unmuted MIDI clips of a track, from how long each pitch class "
             "sounds, leaving out channel 10, and lists the three best candidates, best first, each with tonic, "
             "mode and a confidence from -1 to 1 (the correlation with a major or minor key profile). Without clip or "
             "track it reads the selected MIDI clips, or else the clip open in the piano roll.",
         .aliases = {"find key", "what key", "key finder"},
         .keywords = {"scale", "tonality"},
         .category = "MIDI",
         .schema = {{"properties", {{"clip", {{"type", "string"}}}, {"track", {{"type", "string"}}}}}},
         .run = [&controller, &nav](const Json& params) { return midiKey(controller, nav, params); },
         .menus = {kTrackMenu},
         .display = ResultDisplay::dialog});
}

}  // namespace emerick::app
