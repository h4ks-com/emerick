#pragma once

#include <QObject>
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "emerick/app/project_controller.hpp"
#include "emerick/app/voicebank.hpp"
#include "emerick/app/voices.hpp"
#include "emerick/engine/session.hpp"
#include "emerick/model/document.hpp"
#include "emerick/vocal/singer.hpp"
#include "emerick/vocal/track_phrases.hpp"

namespace emerick::vocal {

// Creates the singer of a voice; throws SingError when the voice cannot sing.
using SingerFactory = std::function<std::unique_ptr<Singer>(const app::Voice&)>;

enum class PhraseState : std::uint8_t { guide, rendering, ready, failed };
inline constexpr std::array<std::string_view, 4> kPhraseStateNames{"guide", "rendering", "ready", "failed"};

struct PhraseStatus {
    TrackPhrase phrase;
    // Names the phrase's render in the cache; empty while the track has no voice that sings.
    std::string key;
    PhraseState state = PhraseState::guide;
    std::string error;
};

// What a voice takes in a phrase: the language codes it sings, the speaker names it sings as and the names of the
// Expression fields it uses, each empty when it takes none, and the language a phrase with none sings in.
struct VoiceChoices {
    std::vector<std::string> languages;
    std::string defaultLanguage;
    std::vector<std::string> speakers;
    std::vector<std::string> expressionFields;
};

struct TrackStatus {
    // Why the track has no voice that sings, naming the fix; empty when it has one.
    std::string voiceError;
    VoiceChoices choices;
    std::vector<PhraseStatus> phrases;

    // Whether a phrase still waits for its render.
    [[nodiscard]] bool rendering() const {
        return voiceError.empty() && std::ranges::any_of(phrases, [](const PhraseStatus& phrase) {
                   return phrase.state == PhraseState::guide || phrase.state == PhraseState::rendering;
               });
    }
};

// Renders the phrases of every vocal track on one worker thread, closest to the playhead first, and keeps each render
// in the cache folder. UI thread, apart from the worker, which renders one phrase at a time with the singer of its
// voice, which we create on the UI thread when a track first asks for its voice.
class Renders {
public:
    Renders(app::ProjectController& controller, const app::Voices& voices, SingerFactory factory,
            std::filesystem::path folder);
    ~Renders();
    Renders(const Renders&) = delete;
    Renders& operator=(const Renders&) = delete;
    Renders(Renders&&) = delete;
    Renders& operator=(Renders&&) = delete;

    // Queues every phrase of the project that has no render yet and drops, or stops, the renders no phrase wants.
    void sync();
    // Forgets the failures of the track's phrases, so they render again at the next sync.
    void retry(const model::Track& track);
    [[nodiscard]] TrackStatus status(const model::Track& track);
    // What the voice takes in a phrase. Throws AppError when the voice cannot sing.
    [[nodiscard]] VoiceChoices choicesOf(const app::Voice& voice);
    // The same, or nothing when the voice cannot sing.
    [[nodiscard]] std::optional<VoiceChoices> tryChoicesOf(const app::Voice& voice);
    // Whether a phrase of the track still waits for its render.
    [[nodiscard]] bool rendering(const model::Track& track);
    // An audio track playing each phrase's render, the guide while it waits for one, and nothing for a phrase that
    // failed. Renders the guide of a phrase into the cache when it has none.
    [[nodiscard]] engine::Track engineTrack(const model::Track& track, const app::PlaybackContext& context);
    [[nodiscard]] const std::filesystem::path& folder() const { return folder_; }

private:
    struct VoiceSinger {
        std::shared_ptr<Singer> singer;
        std::string version;
        VoiceChoices choices;
        std::string error;
    };
    struct Job {
        Phrase phrase;
        double start = 0.0;
        std::shared_ptr<Singer> singer;
    };

    // The singer of the track's voice, or null with the reason it has none in error.
    const VoiceSinger* singerOf(const model::Track& track, std::string& error);
    const VoiceSinger& singerFor(const app::Voice& voice);
    [[nodiscard]] TrackStatus statusAt(const model::Track& track, const core::TempoMap& tempo);
    // We call it with mutex_ held.
    [[nodiscard]] PhraseState stateOf(const std::string& key);
    // The cached guide render of the phrase, or nothing when the cache folder takes no files.
    [[nodiscard]] std::optional<std::filesystem::path> guideFile(const Phrase& phrase);
    void work(const std::stop_token& stop);
    void finished();

    app::ProjectController& controller_;
    const app::Voices& voices_;
    SingerFactory factory_;
    std::filesystem::path folder_;
    std::unique_ptr<Singer> guide_;
    std::map<std::string, VoiceSinger> singers_;

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::map<std::string, Job> queue_;
    std::optional<std::string> inFlight_;
    std::set<std::string> ready_;
    std::map<std::string, std::string> failed_;
    std::atomic<bool> cancel_{false};
    std::atomic<double> playhead_{0.0};

    QObject context_;
    std::jthread worker_;
};

}  // namespace emerick::vocal
