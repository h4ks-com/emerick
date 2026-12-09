#include "diffsinger_models.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

namespace emerick::vocal {

namespace {

constexpr std::int64_t kDiffusionSteps = 1000;
constexpr std::int64_t kAcousticSteps = 20;
constexpr std::int64_t kPitchSteps = 10;
constexpr std::int64_t kVarianceSteps = 20;
constexpr float kRestPitch = 60.0F;

struct VarianceCurve {
    std::string_view name;
    float lowest;
    float highest;
    double Expression::* offset;
    // How far the curve moves for each unit the expression value lies from its neutral value.
    double perUnit;
};

constexpr std::array<VarianceCurve, 4> kVarianceCurves{{
    {.name = "energy", .lowest = -96.0F, .highest = 0.0F, .offset = &Expression::energy, .perUnit = 0.12},
    {.name = "breathiness", .lowest = -96.0F, .highest = 0.0F, .offset = &Expression::breathiness, .perUnit = 0.12},
    {.name = "voicing", .lowest = -96.0F, .highest = 0.0F, .offset = &Expression::voicing, .perUnit = 0.12},
    {.name = "tension", .lowest = -10.0F, .highest = 10.0F, .offset = &Expression::tension, .perUnit = 0.05},
}};

// A gender of 100 shifts by 12 semitones, and a model takes that shift as a share of the semitones it was trained to
// shift on each side; a positive gender shifts down.
constexpr double kGenderSemitones = 12.0;
constexpr double kExpressionStep = 100.0;

float genderInput(double gender, const std::array<double, 2>& keyShiftRange) {
    const double shiftedUp = keyShiftRange[1] == 0.0 ? 0.0 : kGenderSemitones / keyShiftRange[1] / kExpressionStep;
    const double shiftedDown = keyShiftRange[0] == 0.0 ? 0.0 : -kGenderSemitones / keyShiftRange[0] / kExpressionStep;
    return static_cast<float>(gender < 0.0 ? -gender * shiftedUp : -gender * shiftedDown);
}

// Velocity doubles the speed for each 100 above the neutral 100.
float speedInput(double velocity) {
    return static_cast<float>(std::pow(2.0, (velocity - kExpressionStep) / kExpressionStep));
}

std::vector<std::int64_t> tokensOf(const std::vector<std::string>& phonemes, const ModelPhonemes& model) {
    return phonemes | std::views::transform([&](const std::string& phoneme) {
               const auto found = model.tokens.find(phoneme);
               if (found == model.tokens.end()) {
                   throw SingError("the " + model.role + " model has no phoneme \"" + phoneme + "\"");
               }
               return found->second;
           }) |
           std::ranges::to<std::vector>();
}

std::vector<std::int64_t> languagesOf(const std::vector<std::string>& phonemes, const ModelPhonemes& model) {
    return phonemes | std::views::transform([&](const std::string& phoneme) {
               const std::size_t slash = phoneme.find('/');
               const auto found =
                   slash == std::string::npos ? model.languages.end() : model.languages.find(phoneme.substr(0, slash));
               return found == model.languages.end() ? std::int64_t{0} : found->second;
           }) |
           std::ranges::to<std::vector>();
}

Ort::Value scalar(std::int64_t value) { return int64Tensor(std::span(&value, 1), {}); }

Ort::Value scalar(float value) { return floatTensor(std::span(&value, 1), {}); }

// Adds the speaker embedding once per item, shaped [1, count, hidden], when the model sings as a speaker.
void addSpeaker(Tensors& inputs, const ModelPhonemes& model, std::size_t count) {
    if (!model.speaker) {
        return;
    }
    std::vector<float> repeated;
    repeated.reserve(model.speaker->size() * count);
    for (std::size_t index = 0; index < count; ++index) {
        repeated.insert(repeated.end(), model.speaker->begin(), model.speaker->end());
    }
    inputs.emplace("spk_embed", floatTensor(repeated, {1, static_cast<std::int64_t>(count),
                                                       static_cast<std::int64_t>(model.speaker->size())}));
}

// Adds what sets how a diffusion model samples: steps for a rectified flow, a speedup otherwise, and its depth when
// the model takes one.
void addSampling(Tensors& inputs, const OnnxModel& model, std::int64_t steps, std::optional<double> depth = {}) {
    if (model.takes("steps")) {
        inputs.emplace("steps", scalar(steps));
        if (depth) {
            inputs.emplace("depth", scalar(static_cast<float>(*depth)));
        }
        return;
    }
    if (depth && model.takes("depth")) {
        std::int64_t sampledDepth = std::llround(*depth * kDiffusionSteps);
        const std::int64_t speedup = std::max(std::int64_t{1}, sampledDepth / steps);
        sampledDepth = sampledDepth / speedup * speedup;
        inputs.emplace("depth", scalar(sampledDepth));
        inputs.emplace("speedup", scalar(speedup));
        return;
    }
    std::int64_t speedup = std::max(std::int64_t{1}, kDiffusionSteps / steps);
    while (kDiffusionSteps % speedup != 0 && speedup > 1) {
        --speedup;
    }
    inputs.emplace("speedup", scalar(speedup));
}

Tensors encodeTimeline(Predictor& predictor, const FrameTimeline& timeline) {
    Tensors inputs;
    inputs.emplace("tokens", rowOf(tokensOf(timeline.phonemes, predictor.phonemes)));
    inputs.emplace("languages", rowOf(languagesOf(timeline.phonemes, predictor.phonemes)));
    inputs.emplace("ph_dur", rowOf(timeline.frames));
    Tensors encoded = predictor.linguistic.run(std::move(inputs));
    Tensors next;
    next.emplace("encoder_out", takeOutput(encoded, "encoder_out", predictor.phonemes.role));
    next.emplace("ph_dur", rowOf(timeline.frames));
    addSpeaker(next, predictor.phonemes, static_cast<std::size_t>(timeline.totalFrames));
    return next;
}

std::vector<float> filled(std::int64_t count, float value) {
    std::vector<float> values(static_cast<std::size_t>(count), value);
    return values;
}

}  // namespace

ModelPhonemes readModelPhonemes(const ModelConfig& config, std::string role) {
    return {.role = std::move(role),
            .tokens = readPhonemeTokens(config.folder / config.phonemes),
            .languages = readLanguageIds(config),
            .speaker = readSpeakerEmbedding(config, "")};
}

void useSpeaker(std::span<const SpeakerModel> models, const std::string& speaker) {
    std::vector<std::optional<std::vector<float>>> embeddings;
    for (const SpeakerModel& model : models) {
        embeddings.push_back(readSpeakerEmbedding(*model.config, speaker));
    }
    for (std::size_t index = 0; index < models.size(); ++index) {
        models[index].phonemes->speaker = std::move(embeddings[index]);
    }
}

Tensors expressionInputs(const Expression& expression, const std::array<double, 2>& keyShiftRange, std::int64_t frames,
                         const std::function<bool(const std::string&)>& takes) {
    Tensors inputs;
    if (takes("gender")) {
        inputs.emplace("gender", rowOf(filled(frames, genderInput(expression.gender, keyShiftRange))));
    }
    if (takes("velocity")) {
        inputs.emplace("velocity", rowOf(filled(frames, speedInput(expression.velocity))));
    }
    return inputs;
}

void offsetVariances(std::map<std::string, std::vector<float>>& curves, const Expression& expression) {
    for (const VarianceCurve& curve : kVarianceCurves) {
        if (const auto found = curves.find(std::string{curve.name}); found != curves.end()) {
            std::ranges::transform(found->second, found->second.begin(), [&](float value) {
                const double moved = (expression.*curve.offset - Expression{}.*curve.offset) * curve.perUnit;
                return std::clamp(value + static_cast<float>(moved), curve.lowest, curve.highest);
            });
        }
    }
}

Predictor loadPredictor(const ModelConfig& config, const std::string& model, std::string role) {
    if (config.linguistic.empty() || model.empty()) {
        throw SingError(config.folder.string() + "/dsconfig.yaml names no linguistic or " + role + " model");
    }
    return {.phonemes = readModelPhonemes(config, std::move(role)),
            .linguistic = OnnxModel(config.folder / config.linguistic),
            .model = OnnxModel(config.folder / model)};
}

std::vector<double> predictDurations(Predictor& duration, const Sentence& sentence, double frame) {
    const std::vector<std::string> phonemes =
        sentence | std::views::transform(&PhonemeGroup::phonemes) | std::views::join | std::ranges::to<std::vector>();
    const auto groups = std::span(sentence).first(sentence.size() - 1);
    const std::vector<std::int64_t> wordDivision = groups | std::views::transform([](const PhonemeGroup& group) {
                                                       return static_cast<std::int64_t>(group.phonemes.size());
                                                   }) |
                                                   std::ranges::to<std::vector>();
    const std::vector<double> wordLengths =
        std::views::iota(std::size_t{1}, sentence.size()) |
        std::views::transform([&](std::size_t index) { return sentence[index].start - sentence[index - 1].start; }) |
        std::ranges::to<std::vector>();
    const std::vector<std::int64_t> wordFrames = framesOf(wordLengths, frame);
    const std::vector<std::int64_t> pitches =
        groups | std::views::transform([](const PhonemeGroup& group) {
            return std::views::repeat(static_cast<std::int64_t>(group.pitch), group.phonemes.size());
        }) |
        std::views::join | std::ranges::to<std::vector>();

    Tensors inputs;
    inputs.emplace("tokens", rowOf(tokensOf(phonemes, duration.phonemes)));
    inputs.emplace("languages", rowOf(languagesOf(phonemes, duration.phonemes)));
    inputs.emplace("word_div", rowOf(wordDivision));
    inputs.emplace("word_dur", rowOf(wordFrames));
    Tensors encoded = duration.linguistic.run(std::move(inputs));
    Tensors next;
    next.emplace("encoder_out", takeOutput(encoded, "encoder_out", duration.phonemes.role));
    next.emplace("x_masks", takeOutput(encoded, "x_masks", duration.phonemes.role));
    next.emplace("ph_midi", rowOf(pitches));
    next.emplace("word_div", rowOf(wordDivision));
    next.emplace("word_dur", rowOf(wordFrames));
    addSpeaker(next, duration.phonemes, phonemes.size());
    Tensors outputs = duration.model.run(std::move(next));
    if (outputs.empty()) {
        throw SingError("the duration model gives no durations");
    }
    const std::vector<float> predicted = floatsOf(outputs.begin()->second);
    if (predicted.size() != phonemes.size()) {
        throw SingError("the duration model gives " + std::to_string(predicted.size()) + " durations for " +
                        std::to_string(phonemes.size()) + " phonemes");
    }
    return predicted | std::ranges::to<std::vector<double>>();
}

std::vector<float> predictPitch(Predictor& pitch, const FrameTimeline& timeline, const NoteTimeline& notes) {
    Tensors inputs = encodeTimeline(pitch, timeline);
    inputs.emplace("note_midi", rowOf(notes.pitch));
    inputs.emplace("note_rest", boolRowOf(notes.rest));
    inputs.emplace("note_dur", rowOf(notes.frames));
    inputs.emplace("pitch", rowOf(filled(timeline.totalFrames, kRestPitch)));
    inputs.emplace("expr", rowOf(filled(timeline.totalFrames, 1.0F)));
    inputs.emplace("retake", boolRowOf(std::vector<std::uint8_t>(static_cast<std::size_t>(timeline.totalFrames), 1)));
    addSampling(inputs, pitch.model, kPitchSteps);
    Tensors outputs = pitch.model.run(std::move(inputs));
    return floatsOf(takeOutput(outputs, "pitch_pred", "pitch"));
}

std::map<std::string, std::vector<float>> predictVariances(Predictor& variance, const FrameTimeline& timeline,
                                                           const std::vector<float>& pitch,
                                                           const Expression& expression) {
    Tensors inputs = encodeTimeline(variance, timeline);
    inputs.emplace("pitch", rowOf(pitch));
    std::int64_t curves = 0;
    for (const VarianceCurve& curve : kVarianceCurves) {
        if (variance.model.takes(std::string{curve.name})) {
            inputs.emplace(curve.name, rowOf(filled(timeline.totalFrames, 0.0F)));
            ++curves;
        }
    }
    inputs.emplace("retake",
                   boolTensor(std::vector<std::uint8_t>(static_cast<std::size_t>(timeline.totalFrames * curves), 1),
                              {1, timeline.totalFrames, curves}));
    addSampling(inputs, variance.model, kVarianceSteps);
    Tensors outputs = variance.model.run(std::move(inputs));
    std::map<std::string, std::vector<float>> predicted;
    for (const VarianceCurve& curve : kVarianceCurves) {
        if (auto found = outputs.find(std::string{curve.name} + "_pred"); found != outputs.end()) {
            predicted.emplace(curve.name, floatsOf(found->second) | std::views::transform([&](float value) {
                                              return std::clamp(value, curve.lowest, curve.highest);
                                          }) | std::ranges::to<std::vector>());
        }
    }
    offsetVariances(predicted, expression);
    return predicted;
}

std::vector<std::string> neededVariances(const Acoustic& acoustic) {
    return kVarianceCurves | std::views::transform([](const VarianceCurve& curve) { return std::string{curve.name}; }) |
           std::views::filter([&](const std::string& name) { return acoustic.model.takes(name); }) |
           std::ranges::to<std::vector>();
}

Ort::Value renderMel(Acoustic& acoustic, const FrameTimeline& timeline, const std::vector<float>& f0,
                     std::map<std::string, std::vector<float>> variances, const Expression& expression) {
    Tensors inputs = expressionInputs(expression, acoustic.keyShiftRange, timeline.totalFrames,
                                      [&](const std::string& name) { return acoustic.model.takes(name); });
    inputs.emplace("tokens", rowOf(tokensOf(timeline.phonemes, acoustic.phonemes)));
    inputs.emplace("languages", rowOf(languagesOf(timeline.phonemes, acoustic.phonemes)));
    inputs.emplace("durations", rowOf(timeline.frames));
    inputs.emplace("f0", rowOf(f0));
    for (const std::string& name : neededVariances(acoustic)) {
        const auto found = variances.find(name);
        if (found == variances.end()) {
            throw SingError("the acoustic model needs " + name + ", which the voice's variance model does not predict");
        }
        if (std::cmp_not_equal(found->second.size(), timeline.totalFrames)) {
            throw SingError("the variance model gives " + std::to_string(found->second.size()) + " frames of " + name +
                            " for " + std::to_string(timeline.totalFrames));
        }
        inputs.emplace(name, rowOf(found->second));
    }
    addSpeaker(inputs, acoustic.phonemes, static_cast<std::size_t>(timeline.totalFrames));
    const double depth = acoustic.model.takes("steps") ? acoustic.maxDepth : acoustic.maxDepth / kDiffusionSteps;
    addSampling(inputs, acoustic.model, kAcousticSteps, std::min(1.0, depth));
    Tensors outputs = acoustic.model.run(std::move(inputs));
    return takeOutput(outputs, "mel", "acoustic");
}

}  // namespace emerick::vocal
