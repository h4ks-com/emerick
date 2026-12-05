#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "diffsinger_config.hpp"
#include "emerick/vocal/diffsinger_timing.hpp"
#include "onnx_model.hpp"

namespace emerick::vocal {

// What a model reads its phonemes with: their ids, the ids of their languages and the speaker it sings as.
struct ModelPhonemes {
    std::string role;
    PhonemeTokens tokens;
    PhonemeTokens languages;
    std::optional<std::vector<float>> speaker;
};

[[nodiscard]] ModelPhonemes readModelPhonemes(const ModelConfig& config, std::string role);

// A linguistic encoder and the duration, pitch or variance model it feeds.
struct Predictor {
    ModelPhonemes phonemes;
    OnnxModel linguistic;
    OnnxModel model;
};

[[nodiscard]] Predictor loadPredictor(const ModelConfig& config, const std::string& model, std::string role);

// The frames the duration model predicts for each phoneme of a sentence.
[[nodiscard]] std::vector<double> predictDurations(Predictor& duration, const Sentence& sentence, double frame);

// The phonemes of a padded timeline and the frames each lasts.
struct FrameTimeline {
    std::vector<std::string> phonemes;
    std::vector<std::int64_t> frames;
    std::int64_t totalFrames = 0;
};

// The sung pitch in MIDI notes per frame.
[[nodiscard]] std::vector<float> predictPitch(Predictor& pitch, const FrameTimeline& timeline,
                                              const NoteTimeline& notes);

// The curves the variance model predicts (energy, breathiness, voicing, tension) per frame, by name.
[[nodiscard]] std::map<std::string, std::vector<float>> predictVariances(Predictor& variance,
                                                                         const FrameTimeline& timeline,
                                                                         const std::vector<float>& pitch);

// The acoustic model and its sampling depth.
struct Acoustic {
    ModelPhonemes phonemes;
    OnnxModel model;
    double maxDepth = 0.0;
};

// The variance curves the acoustic model takes.
[[nodiscard]] std::vector<std::string> neededVariances(const Acoustic& acoustic);

// The mel spectrogram, shaped [1, frames, bins], for f0 in Hz per frame.
[[nodiscard]] Ort::Value renderMel(Acoustic& acoustic, const FrameTimeline& timeline, const std::vector<float>& f0,
                                   std::map<std::string, std::vector<float>> variances);

}  // namespace emerick::vocal
