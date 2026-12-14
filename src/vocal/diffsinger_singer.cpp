#include "emerick/vocal/diffsinger_singer.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <ranges>
#include <system_error>
#include <utility>

#include "cmudict.hpp"
#include "diffsinger_models.hpp"
#include "emerick/core/join.hpp"
#include "emerick/engine/resample.hpp"
#include "emerick/vocal/diffsinger_timing.hpp"
#include "emerick/vocal/pitch_line.hpp"

namespace emerick::vocal {

namespace {

bool isFile(const std::filesystem::path& path) {
    std::error_code ignored;
    return std::filesystem::is_regular_file(path, ignored);
}

std::optional<ModelConfig> optionalConfig(const std::filesystem::path& folder, const std::filesystem::path& bank) {
    return isFile(folder / "dsconfig.yaml") ? std::optional{readModelConfig(folder, bank)} : std::nullopt;
}

void checkFrames(const ModelConfig& config, const MelFormat& acoustic) {
    if (config.mel.sampleRate != acoustic.sampleRate || config.mel.hopSize != acoustic.hopSize) {
        throw SingError(config.folder.string() + " runs at another frame rate than the voice's acoustic model");
    }
}

// The cents of the phrase's pitch offset at seconds, zero past its end.
double offsetAt(const Phrase& phrase, double seconds) {
    if (phrase.pitchOffset.empty() || seconds >= static_cast<double>(phrase.pitchOffset.size()) * kCurveStep) {
        return 0.0;
    }
    const double cents = lineAt(phrase.pitchOffset, kCurveStep, seconds);
    return std::isnan(cents) ? 0.0 : cents;
}

// Multiplies the mel values so a vocoder that reads logarithms in another base reads the same spectrum.
void convertMelBase(Ort::Value& mel, const std::string& from, const std::string& to) {
    if (from == to) {
        return;
    }
    const float scale = to == "e" ? std::numbers::ln10_v<float> : std::numbers::log10e_v<float>;
    const auto count = mel.GetTensorTypeAndShapeInfo().GetElementCount();
    std::ranges::transform(std::span(mel.GetTensorMutableData<float>(), count), mel.GetTensorMutableData<float>(),
                           [scale](float value) { return value * scale; });
}

class DiffSinger final : public Singer {
public:
    DiffSinger(ModelConfig root, ModelConfig duration, std::optional<ModelConfig> pitch,
               std::optional<ModelConfig> variance, VocoderConfig vocoder)
        : root_(std::move(root)),
          duration_(std::move(duration)),
          pitch_(std::move(pitch)),
          variance_(std::move(variance)),
          vocoder_(std::move(vocoder)) {}

    [[nodiscard]] std::optional<SungPhrase> sing(const Phrase& phrase, const std::atomic<bool>& stop) override;
    [[nodiscard]] std::string version() const override { return "diffsinger-3"; }
    [[nodiscard]] std::vector<std::string> languages() const override {
        std::vector<std::string> codes = readLanguageIds(duration_) | std::views::keys | std::ranges::to<std::vector>();
        std::ranges::sort(codes);
        return codes.empty() ? dictionaryLanguages(duration_.folder) : codes;
    }
    [[nodiscard]] std::string defaultLanguage() const override {
        const PhonemeTokens ids = readLanguageIds(duration_);
        return ids.empty()
                   ? std::string{}
                   : std::ranges::min_element(ids, {}, [](const auto& language) { return language.second; })->first;
    }
    [[nodiscard]] std::vector<std::string> speakers() const override {
        std::vector<const ModelConfig*> configs{&root_, &duration_};
        if (pitch_) {
            configs.push_back(&*pitch_);
        }
        if (variance_) {
            configs.push_back(&*variance_);
        }
        return sharedSpeakers(configs);
    }
    [[nodiscard]] std::vector<std::string> expressionFields() const override { return root_.expressionFields; }

private:
    struct Models {
        Predictor duration;
        std::optional<Predictor> pitch;
        std::optional<Predictor> variance;
        Acoustic acoustic;
        OnnxModel vocoder;
    };

    Models& models();
    void singAs(Models& loaded, const std::string& asked);
    const PhonemeDictionary& dictionaryFor(const std::string& language);
    [[nodiscard]] std::string languageOf(const Phrase& phrase, const PhonemeTokens& languages) const;
    [[nodiscard]] std::vector<float> pitchOf(const Phrase& phrase, const std::vector<Phone>& phones,
                                             const FrameTimeline& timeline, double start,
                                             const PhonemeDictionary& dictionary);
    [[nodiscard]] SungPhrase sungPhrase(const Phrase& phrase, const std::vector<float>& waveform,
                                        const std::vector<Phone>& phones, const std::vector<float>& pitch,
                                        double start) const;

    ModelConfig root_;
    ModelConfig duration_;
    std::optional<ModelConfig> pitch_;
    std::optional<ModelConfig> variance_;
    VocoderConfig vocoder_;
    std::unique_ptr<Models> models_;
    std::optional<std::string> speaker_;
    std::map<std::filesystem::path, PhonemeDictionary> dictionaries_;
};

DiffSinger::Models& DiffSinger::models() {
    if (!models_) {
        const auto optionalPredictor = [](const std::optional<ModelConfig>& config, const std::string& model,
                                          const std::string& role) -> std::optional<Predictor> {
            if (!config) {
                return std::nullopt;
            }
            return loadPredictor(*config, model, role);
        };
        models_ = std::make_unique<Models>(
            Models{.duration = loadPredictor(duration_, duration_.duration, "duration"),
                   .pitch = optionalPredictor(pitch_, pitch_ ? pitch_->pitch : "", "pitch"),
                   .variance = optionalPredictor(variance_, variance_ ? variance_->variance : "", "variance"),
                   .acoustic = {.phonemes = readModelPhonemes(root_, "acoustic"),
                                .model = OnnxModel(configFile(root_, root_.acoustic)),
                                .maxDepth = root_.maxDepth,
                                .keyShiftRange = root_.keyShiftRange},
                   .vocoder = OnnxModel(vocoder_.model)});
    }
    return *models_;
}

void DiffSinger::singAs(Models& loaded, const std::string& asked) {
    const std::string speaker = resolvedSpeaker(speakers(), asked);
    if (speaker_ == speaker) {
        return;
    }
    std::vector<SpeakerModel> speakerModels{{&loaded.duration.phonemes, &duration_},
                                            {&loaded.acoustic.phonemes, &root_}};
    if (loaded.pitch && pitch_) {
        speakerModels.push_back({&loaded.pitch->phonemes, &*pitch_});
    }
    if (loaded.variance && variance_) {
        speakerModels.push_back({&loaded.variance->phonemes, &*variance_});
    }
    useSpeaker(speakerModels, speaker);
    speaker_ = speaker;
}

const PhonemeDictionary& DiffSinger::dictionaryFor(const std::string& language) {
    std::filesystem::path file = dictionaryFile(duration_.folder, language);
    if (language.empty() || !isFile(file)) {
        file = dictionaryFile(duration_.folder, "");
    }
    if (const auto found = dictionaries_.find(file); found != dictionaries_.end()) {
        return found->second;
    }
    return dictionaries_.emplace(file, readDictionary(file)).first->second;
}

std::string DiffSinger::languageOf(const Phrase& phrase, const PhonemeTokens& languages) const {
    if (languages.empty()) {
        return phrase.language;
    }
    if (phrase.language.empty()) {
        return defaultLanguage();
    }
    if (!languages.contains(phrase.language)) {
        throw SingError(root_.folder.filename().string() + " sings " + core::join(languages | std::views::keys, ", ") +
                        ", not " + phrase.language);
    }
    return phrase.language;
}

std::vector<float> DiffSinger::pitchOf(const Phrase& phrase, const std::vector<Phone>& phones,
                                       const FrameTimeline& timeline, double start,
                                       const PhonemeDictionary& dictionary) {
    const double frame = root_.mel.frameSeconds();
    const auto frames = std::views::iota(std::int64_t{0}, timeline.totalFrames);
    std::vector<double> notes;
    if (Models& loaded = models(); loaded.pitch) {
        const NoteTimeline noteInputs =
            noteTimeline(phrase.notes, phones, start, frame, timeline.totalFrames, dictionary);
        notes = predictPitch(*loaded.pitch, timeline, noteInputs) | std::ranges::to<std::vector<double>>();
    } else {
        const std::vector<double> line = heldLine(notePitchLine(phrase), phrase.notes.front().pitch);
        notes = frames | std::views::transform([&](std::int64_t index) {
                    return lineAt(line, kCurveStep, start + static_cast<double>(index) * frame);
                }) |
                std::ranges::to<std::vector>();
    }
    notes.resize(static_cast<std::size_t>(timeline.totalFrames), notes.empty() ? 60.0 : notes.back());
    return frames | std::views::transform([&](std::int64_t index) {
               const double seconds = start + static_cast<double>(index) * frame;
               return static_cast<float>(notes[static_cast<std::size_t>(index)] + offsetAt(phrase, seconds) / 100.0);
           }) |
           std::ranges::to<std::vector>();
}

SungPhrase DiffSinger::sungPhrase(const Phrase& phrase, const std::vector<float>& waveform,
                                  const std::vector<Phone>& phones, const std::vector<float>& pitch,
                                  double start) const {
    const int rate = vocoder_.mel.sampleRate;
    const auto length = static_cast<std::int64_t>(std::ceil(phrase.length * rate));
    const std::int64_t offset = std::llround(start * rate);
    std::vector<float> placed(static_cast<std::size_t>(std::max(std::int64_t{0}, length)), 0.0F);
    for (std::int64_t index = std::max(std::int64_t{0}, offset);
         index < length && index - offset < std::ssize(waveform); ++index) {
        placed[static_cast<std::size_t>(index)] = waveform[static_cast<std::size_t>(index - offset)];
    }
    SungPhrase sung{.samples = engine::resampled(placed, rate, phrase.sampleRate),
                    .sampleRate = phrase.sampleRate,
                    .pitch = notePitchLine(phrase),
                    .phonemes = {},
                    .notices = {}};
    sung.samples.resize(static_cast<std::size_t>(std::ceil(phrase.length * phrase.sampleRate)), 0.0F);

    const std::vector<double> frames = pitch | std::ranges::to<std::vector<double>>();
    const double frame = root_.mel.frameSeconds();
    for (std::size_t step = 0; step < sung.pitch.size(); ++step) {
        const double seconds = static_cast<double>(step) * kCurveStep;
        const bool voiced = std::ranges::any_of(phones, [&](const Phone& phone) {
            return !isSilence(phone.phoneme) && phone.start <= seconds && seconds < phone.end;
        });
        sung.pitch[step] = voiced ? lineAt(frames, frame, seconds - start) : std::nan("");
    }
    for (const Phone& phone : phones) {
        const double from = std::max(0.0, phone.start);
        const double to = std::min(phone.end, phrase.length);
        if (to > from) {
            sung.phonemes.push_back({.phoneme = phone.phoneme, .start = from, .length = to - from});
        }
    }
    return sung;
}

std::optional<SungPhrase> DiffSinger::sing(const Phrase& phrase, const std::atomic<bool>& stop) {
    if (phrase.notes.empty()) {
        SungPhrase silent{
            .samples = std::vector<float>(static_cast<std::size_t>(std::ceil(phrase.length * phrase.sampleRate))),
            .sampleRate = phrase.sampleRate,
            .pitch = notePitchLine(phrase),
            .phonemes = {},
            .notices = {}};
        return silent;
    }
    Models& loaded = models();
    singAs(loaded, phrase.speaker);
    const std::string language = languageOf(phrase, loaded.duration.phonemes.languages);
    const Lexicon lexicon{.dictionary = &dictionaryFor(language),
                          .tokens = &loaded.duration.phonemes.tokens,
                          .language = language,
                          .cmudict = cmudictFor(language)};
    const double frame = root_.mel.frameSeconds();
    std::vector<std::vector<Phone>> sentences;
    std::vector<std::string> notices;
    for (const Sentence& sentence : sentencesOf(phrase.notes, lexicon, &notices)) {
        if (stop) {
            return std::nullopt;
        }
        sentences.push_back(alignSentence(sentence, predictDurations(loaded.duration, sentence, frame), frame));
    }
    const std::vector<Phone> phones = joinSentences(sentences);
    const std::vector<Segment> segments = paddedSegments(phones, frame);
    FrameTimeline timeline{
        .phonemes = segments | std::views::transform(&Segment::phoneme) | std::ranges::to<std::vector>(),
        .frames = framesOf(segments | std::views::transform(&Segment::length) | std::ranges::to<std::vector>(), frame)};
    timeline.totalFrames = std::accumulate(timeline.frames.begin(), timeline.frames.end(), std::int64_t{0});
    const double start = phones.front().start - kPaddingFrames * frame;
    if (stop) {
        return std::nullopt;
    }
    const std::vector<float> pitch = pitchOf(phrase, phones, timeline, start, *lexicon.dictionary);
    std::map<std::string, std::vector<float>> variances;
    if (!neededVariances(loaded.acoustic).empty()) {
        if (!loaded.variance) {
            throw SingError(root_.folder.filename().string() +
                            " has no dsvariance model, which its acoustic model needs");
        }
        if (stop) {
            return std::nullopt;
        }
        variances = predictVariances(*loaded.variance, timeline, pitch, phrase.expression);
    }
    if (stop) {
        return std::nullopt;
    }
    const std::vector<float> f0 = pitch |
                                  std::views::transform([](float note) { return static_cast<float>(hertzOf(note)); }) |
                                  std::ranges::to<std::vector>();
    Ort::Value mel = renderMel(loaded.acoustic, timeline, f0, std::move(variances), phrase.expression);
    convertMelBase(mel, root_.mel.melBase, vocoder_.mel.melBase);
    if (stop) {
        return std::nullopt;
    }
    Tensors inputs;
    inputs.emplace("mel", std::move(mel));
    inputs.emplace("f0", rowOf(f0));
    Tensors outputs = loaded.vocoder.run(std::move(inputs));
    if (outputs.empty()) {
        throw SingError("the vocoder gives no waveform");
    }
    SungPhrase sung = sungPhrase(phrase, floatsOf(outputs.begin()->second), phones, pitch, start);
    sung.notices = std::move(notices);
    return sung;
}

std::filesystem::path vocoderFolder(const std::filesystem::path& voiceFolder, const ModelConfig& root,
                                    const std::filesystem::path& dependencyFolder) {
    if (isFile(voiceFolder / "dsvocoder" / "vocoder.yaml")) {
        return voiceFolder / "dsvocoder";
    }
    if (root.vocoder.empty()) {
        throw SingError(voiceFolder.filename().string() + " names no vocoder in its dsconfig.yaml");
    }
    const std::filesystem::path name = root.vocoder;
    if (name.filename() != name || name == "." || name == "..") {
        throw SingError(voiceFolder.filename().string() + " names the vocoder " + root.vocoder +
                        ", which is no vocoder folder name");
    }
    const std::filesystem::path folder = dependencyFolder / name;
    if (!isFile(folder / "vocoder.yaml")) {
        throw SingError(voiceFolder.filename().string() + " sings through the vocoder " + root.vocoder +
                        ", which is not installed; install it from the voices dialog or with voice.installVocoder");
    }
    return folder;
}

}  // namespace

std::unique_ptr<Singer> openDiffSinger(const std::filesystem::path& voiceFolder,
                                       const std::filesystem::path& dependencyFolder,
                                       const std::filesystem::path& bankFolder) {
    if (!isFile(voiceFolder / "dsconfig.yaml")) {
        throw SingError(voiceFolder.string() + " holds no DiffSinger voicebank; it has no dsconfig.yaml");
    }
    const std::filesystem::path& bank = bankFolder.empty() ? voiceFolder : bankFolder;
    ModelConfig root = readModelConfig(voiceFolder, bank);
    if (root.acoustic.empty()) {
        throw SingError(voiceFolder.filename().string() + " names no acoustic model in its dsconfig.yaml");
    }
    std::optional<ModelConfig> duration = optionalConfig(voiceFolder / "dsdur", bank);
    if (!duration) {
        throw SingError(voiceFolder.filename().string() + " has no dsdur duration model");
    }
    std::optional<ModelConfig> pitch = optionalConfig(voiceFolder / "dspitch", bank);
    std::optional<ModelConfig> variance = optionalConfig(voiceFolder / "dsvariance", bank);
    for (const std::optional<ModelConfig>& config : {duration, pitch, variance}) {
        if (config) {
            checkFrames(*config, root.mel);
        }
    }
    const std::filesystem::path vocoderRoot = vocoderFolder(voiceFolder, root, dependencyFolder);
    const bool ownVocoder = vocoderRoot == voiceFolder / "dsvocoder";
    VocoderConfig vocoder = readVocoderConfig(vocoderRoot, ownVocoder ? bank : vocoderRoot);
    if (vocoder.mel.sampleRate != root.mel.sampleRate || vocoder.mel.hopSize != root.mel.hopSize ||
        vocoder.mel.melBins != root.mel.melBins || vocoder.mel.melScale != root.mel.melScale) {
        throw SingError("the vocoder " + root.vocoder + " reads another mel spectrogram than " +
                        voiceFolder.filename().string() + " writes");
    }
    return std::make_unique<DiffSinger>(std::move(root), *std::move(duration), std::move(pitch), std::move(variance),
                                        std::move(vocoder));
}

}  // namespace emerick::vocal
