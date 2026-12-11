// The worker thread renders one queued phrase at a time with its voice's singer, writes the render into the cache and
// tells the UI thread, which queues again and converts the vocal tracks for the engine again.
#include "emerick/vocal/renders.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "emerick/app/session_mapping.hpp"
#include "emerick/app/voicebank.hpp"
#include "emerick/vocal/guide_singer.hpp"
#include "render_cache.hpp"

namespace emerick::vocal {

namespace {

// A voice ignores the speaker and expression it does not take, so those must not change its render key.
void limitToChoices(Phrase& phrase, const VoiceChoices& choices) {
    if (choices.speakers.empty()) {
        phrase.speaker.clear();
    }
    for (const ExpressionField& field : kExpressionFields) {
        if (!std::ranges::contains(choices.expressionFields, field.name)) {
            phrase.expression.*field.member = field.standard;
        }
    }
}

}  // namespace

Renders::Renders(app::ProjectController& controller, const app::Voices& voices, SingerFactory factory,
                 std::filesystem::path folder)
    : controller_(controller),
      voices_(voices),
      factory_(std::move(factory)),
      folder_(std::move(folder)),
      guide_(guideSinger()),
      worker_([this](const std::stop_token& stop) { work(stop); }) {
    QObject::connect(&controller_, &app::ProjectController::projectChanged, &context_, [this] { sync(); });
    QObject::connect(&controller_, &app::ProjectController::transportChanged, &context_, [this] {
        playhead_ = controller_.project().document().tempo.ticksToSeconds(controller_.positionTicks());
    });
    QObject::connect(&voices_, &app::Voices::installedChanged, &context_, [this] {
        singers_.clear();
        sync();
    });
}

Renders::~Renders() {
    worker_.request_stop();
    cancel_ = true;
}

const Renders::VoiceSinger* Renders::singerOf(const model::Track& track, std::string& error) {
    const VocalSettings settings = settingsOf(track);
    if (settings.voice.empty()) {
        error = "Choose a voice for " + track.name + " in its inspector";
        return nullptr;
    }
    const auto voice = std::ranges::find(voices_.installed(), settings.voice, &app::Voice::id);
    if (voice == voices_.installed().end()) {
        error = "Install the voice " + settings.voice + " or choose another voice for " + track.name;
        return nullptr;
    }
    const VoiceSinger& made = singerFor(*voice);
    if (!made.error.empty()) {
        error = "Choose another voice for " + track.name + ", " + voice->name + " cannot sing: " + made.error;
        return nullptr;
    }
    return &made;
}

const Renders::VoiceSinger& Renders::singerFor(const app::Voice& voice) {
    auto found = singers_.find(voice.id);
    if (found == singers_.end()) {
        VoiceSinger made;
        try {
            made.singer = factory_(voice);
            std::vector<std::filesystem::path> folders{voice.bank};
            if (!voice.vocoder.empty()) {
                folders.push_back(app::vocoderFolder(voices_.folder()) / voice.vocoder);
            }
            made.version = made.singer->version() + "\n" + folderStamp(folders);
            made.choices = {.languages = made.singer->languages(),
                            .defaultLanguage = made.singer->defaultLanguage(),
                            .speakers = made.singer->speakers(),
                            .expressionFields = made.singer->expressionFields()};
        } catch (const SingError& failed) {
            made.error = failed.what();
        }
        found = singers_.emplace(voice.id, std::move(made)).first;
    }
    return found->second;
}

VoiceChoices Renders::choicesOf(const app::Voice& voice) {
    const VoiceSinger& made = singerFor(voice);
    if (!made.error.empty()) {
        throw app::AppError(voice.name + " cannot sing: " + made.error);
    }
    return made.choices;
}

std::optional<VoiceChoices> Renders::tryChoicesOf(const app::Voice& voice) {
    const VoiceSinger& made = singerFor(voice);
    return made.error.empty() ? std::optional{made.choices} : std::nullopt;
}

PhraseState Renders::stateOf(const std::string& key) {
    if (inFlight_ == key) {
        return PhraseState::rendering;
    }
    if (failed_.contains(key)) {
        return PhraseState::failed;
    }
    if (!ready_.contains(key) && !std::filesystem::exists(renderFile(folder_, key))) {
        return PhraseState::guide;
    }
    ready_.insert(key);
    return PhraseState::ready;
}

void Renders::sync() {
    const model::Document& document = controller_.project().document();
    const auto rate = static_cast<int>(controller_.sampleRate());
    std::map<std::string, Job> wanted;
    for (const model::Track& track : document.tracks | std::views::filter(isVocal)) {
        std::string error;
        const VoiceSinger* singer = singerOf(track, error);
        if (singer == nullptr) {
            continue;
        }
        const std::string voice = settingsOf(track).voice;
        for (TrackPhrase& phrase : trackPhrases(track, document.tempo, rate)) {
            limitToChoices(phrase.phrase, singer->choices);
            const std::string key = renderKey(voice, singer->version, phrase.phrase);
            wanted.try_emplace(
                key, Job{.phrase = std::move(phrase.phrase), .start = phrase.start, .singer = singer->singer});
        }
    }
    {
        const std::scoped_lock lock(mutex_);
        std::erase_if(queue_, [&](const auto& entry) { return !wanted.contains(entry.first); });
        cancel_ = inFlight_.has_value() && !wanted.contains(*inFlight_);
        for (auto& [key, job] : wanted) {
            if (stateOf(key) == PhraseState::guide) {
                queue_.insert_or_assign(key, std::move(job));
            }
        }
    }
    wake_.notify_one();
}

void Renders::retry(const model::Track& track) {
    const TrackStatus current = status(track);
    const std::scoped_lock lock(mutex_);
    for (const PhraseStatus& phrase : current.phrases) {
        failed_.erase(phrase.key);
    }
}

TrackStatus Renders::status(const model::Track& track) {
    return statusAt(track, controller_.project().document().tempo);
}

TrackStatus Renders::statusAt(const model::Track& track, const core::TempoMap& tempo) {
    TrackStatus result;
    const VoiceSinger* singer = singerOf(track, result.voiceError);
    if (singer != nullptr) {
        result.choices = singer->choices;
    }
    const std::string voice = settingsOf(track).voice;
    for (TrackPhrase& phrase : trackPhrases(track, tempo, static_cast<int>(controller_.sampleRate()))) {
        PhraseStatus status{.phrase = std::move(phrase), .key = {}, .state = PhraseState::guide, .error = {}};
        if (singer != nullptr) {
            limitToChoices(status.phrase.phrase, singer->choices);
            status.key = renderKey(voice, singer->version, status.phrase.phrase);
            const std::scoped_lock lock(mutex_);
            status.state = stateOf(status.key);
            if (status.state == PhraseState::failed) {
                status.error = failed_.at(status.key);
            }
        }
        result.phrases.push_back(std::move(status));
    }
    return result;
}

bool Renders::rendering(const model::Track& track) { return status(track).rendering(); }

std::optional<std::filesystem::path> Renders::guideFile(const Phrase& phrase) {
    Phrase sounds = phrase;
    for (SungNote& note : sounds.notes) {
        note.lyric.clear();
        note.phonemes.clear();
    }
    const std::string key = renderKey("guide", guide_->version(), sounds);
    std::filesystem::path file = renderFile(folder_, key);
    if (std::filesystem::exists(file)) {
        return file;
    }
    const std::atomic<bool> never{false};
    const std::optional<SungPhrase> sung = guide_->sing(phrase, never);
    if (!sung) {
        return std::nullopt;
    }
    try {
        storeRender(folder_, key, *sung, phrase.sampleRate);
    } catch (const app::AppError&) {
        return std::nullopt;
    }
    return file;
}

engine::Track Renders::engineTrack(const model::Track& track, const app::PlaybackContext& context) {
    engine::Track result = app::audioEngineTrack(track, context.folder);
    result.audioIn = {};
    result.armed = false;
    const TrackStatus current = statusAt(track, context.tempo);
    for (const PhraseStatus& phrase : current.phrases) {
        if (phrase.state == PhraseState::failed) {
            continue;
        }
        const std::optional<std::filesystem::path> file =
            phrase.state == PhraseState::ready ? renderFile(folder_, phrase.key) : guideFile(phrase.phrase.phrase);
        if (!file) {
            continue;
        }
        engine::AudioClip clip;
        clip.path = *file;
        clip.start = phrase.phrase.startTick;
        clip.length = phrase.phrase.endTick - phrase.phrase.startTick;
        result.audioClips.push_back(std::move(clip));
    }
    return result;
}

void Renders::work(const std::stop_token& stop) {
    std::unique_lock lock(mutex_);
    while (wake_.wait(lock, stop, [this] { return !queue_.empty(); })) {
        const double playhead = playhead_;
        const auto distance = [playhead](const auto& entry) {
            const Job& job = entry.second;
            const double end = job.start + job.phrase.length;
            return end < playhead ? std::pair{true, playhead - end}
                                  : std::pair{false, std::max(0.0, job.start - playhead)};
        };
        auto picked = queue_.extract(std::ranges::min_element(queue_, {}, distance));
        const std::string& key = picked.key();
        const Job job = std::move(picked.mapped());
        inFlight_ = key;
        cancel_ = stop.stop_requested();
        lock.unlock();

        std::optional<std::string> error;
        bool stored = false;
        try {
            if (const std::optional<SungPhrase> sung = job.singer->sing(job.phrase, cancel_)) {
                storeRender(folder_, key, *sung, job.phrase.sampleRate);
                stored = true;
            }
        } catch (const SingError& failed) {
            error = failed.what();
        } catch (const app::AppError& failed) {
            error = failed.what();
        }

        lock.lock();
        inFlight_.reset();
        if (stored) {
            ready_.insert(key);
        } else if (error) {
            failed_.insert_or_assign(key, *error);
        }
        QMetaObject::invokeMethod(&context_, [this] { finished(); }, Qt::QueuedConnection);
    }
}

void Renders::finished() {
    sync();
    for (const model::Track& track : controller_.project().document().tracks | std::views::filter(isVocal)) {
        controller_.reconvert(track.id);
    }
}

}  // namespace emerick::vocal
