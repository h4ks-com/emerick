#pragma once

#include <QObject>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/engine/onsets.hpp"
#include "emerick/engine/warp.hpp"
#include "emerick/model/document.hpp"

namespace emerick::app {

inline constexpr double kDefaultOnsetSensitivity = 0.5;

// The onsets of an audio file and the stretch mode they suggest.
struct AudioOnsets {
    std::vector<engine::Onset> onsets;
    engine::StretchMode recommended = engine::StretchMode::poly;
    double sampleRate = 0.0;
};

// The stretch mode the model names for the engine's.
model::StretchMode modelMode(engine::StretchMode mode);

// The audio file a clip plays, resolved against the project folder.
std::filesystem::path clipFile(const model::AudioClip& clip, const std::filesystem::path& folder);
// The clip's markers as engine warp points over the clip's span on the timeline, in frames at sampleRate from the
// clip's start.
std::vector<engine::WarpPoint> warpPoints(const model::AudioClip& clip, const core::TempoMap& tempo, double sampleRate);
// The frames the clip spans on the timeline.
core::Frames clipFrames(const model::AudioClip& clip, const core::TempoMap& tempo, double sampleRate);
// The second on the timeline at which the clip plays its file at srcSec, through its markers or, without any, from its
// source offset.
double timelineSeconds(const model::AudioClip& clip, const core::TempoMap& tempo, double sampleRate, double srcSec);

// Worker thread: renders warped audio clips into <project>/cache/warp one at a time, and the UI thread plays each
// render once it lands. A clip whose markers change drops its queued render and stops the one in progress.
class WarpRenders : public QObject {
    Q_OBJECT

public:
    explicit WarpRenders(QObject* parent = nullptr);
    ~WarpRenders() override;
    WarpRenders(const WarpRenders&) = delete;
    WarpRenders& operator=(const WarpRenders&) = delete;
    WarpRenders(WarpRenders&&) = delete;
    WarpRenders& operator=(WarpRenders&&) = delete;

    // The render the clip plays, or nullopt while it has none or plays its own file.
    std::optional<std::filesystem::path> renderedFile(const model::AudioClip& clip, const core::TempoMap& tempo,
                                                      const std::filesystem::path& folder, double sampleRate);
    // Queues a render for every warped clip of the document that lacks one, and drops every other queued render.
    void sync(const model::Document& document, const std::filesystem::path& folder, double sampleRate);
    // Whether a warped clip on an unmuted track still waits for its render.
    bool rendering(const model::Document& document, const std::filesystem::path& folder, double sampleRate);
    // The error of the clip's last failed render, empty when it has none.
    std::string error(const model::AudioClip& clip, const core::TempoMap& tempo, const std::filesystem::path& folder,
                      double sampleRate);

    // Analyzes the file once per sensitivity while it stays the same. Throws AppError when it cannot be read.
    std::shared_ptr<const AudioOnsets> onsets(const std::filesystem::path& file, double sensitivity);
    // The file's onsets once analyzed, empty when it cannot be read. Until then it returns nullptr, and a thread of its
    // own analyzes the file and emits onsetsAnalyzed, so the UI thread never waits on a long file.
    std::shared_ptr<const AudioOnsets> analyzedOnsets(const std::filesystem::path& file, double sensitivity);

signals:
    // A render landed or failed; the UI thread reconverts the tracks that play warped clips.
    void rendered();
    void onsetsAnalyzed();

private:
    struct Job {
        std::filesystem::path source;
        std::vector<engine::WarpPoint> points;
        std::size_t frames = 0;
        model::StretchMode mode = model::StretchMode::automatic;
        double sampleRate = 0.0;
        std::filesystem::path target;
    };
    struct Wanted {
        std::string key;
        Job job;
    };
    static std::optional<Wanted> wanted(const model::AudioClip& clip, const core::TempoMap& tempo,
                                        const std::filesystem::path& folder, double sampleRate);
    void work(const std::stop_token& stop);
    void analyze(const std::stop_token& stop);
    void render(const Job& job);

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::map<std::string, Job> queue_;
    std::optional<std::string> inFlight_;
    std::set<std::string> ready_;
    std::map<std::string, std::string> failed_;
    std::atomic<bool> cancel_{false};
    std::mutex onsetsMutex_;
    std::map<std::string, std::shared_ptr<const AudioOnsets>> onsets_;
    std::condition_variable_any analyze_;
    std::map<std::string, std::pair<std::filesystem::path, double>> pending_;
    std::set<std::string> unreadable_;
    // Declared last, so the threads stop before the members they read go away.
    std::jthread worker_;
    std::jthread analyzer_;
};

}  // namespace emerick::app
