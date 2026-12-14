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
#include <vector>

#include "emerick/app/onset_cache.hpp"
#include "emerick/core/warp_map.hpp"
#include "emerick/engine/session.hpp"
#include "emerick/model/document.hpp"

namespace emerick::app {

// Renders warped audio clips into <project>/cache/warp on a worker thread, one at a time, named by what they hold so a
// moved or copied project keeps them. A clip whose markers change drops its queued render and stops the one in
// progress.
class WarpRenders : public QObject {
    Q_OBJECT

public:
    explicit WarpRenders(QObject* parent = nullptr);
    ~WarpRenders() override;
    WarpRenders(const WarpRenders&) = delete;
    WarpRenders& operator=(const WarpRenders&) = delete;
    WarpRenders(WarpRenders&&) = delete;
    WarpRenders& operator=(WarpRenders&&) = delete;

    // Plans a render for every warped clip of the document, queues those it lacks and drops every other queued
    // render. It retries the renders that failed. A clip in auto mode waits for its file's onsets, and a sync after
    // onsets lands plans it.
    void sync(const model::Document& document, const std::filesystem::path& folder, double sampleRate,
              OnsetCache& onsets);
    // The render the clip plays, or nullopt while it has none or plays its own file.
    std::optional<std::filesystem::path> renderedFile(const model::AudioClip& clip,
                                                      const std::filesystem::path& folder);
    // Whether a warped clip of the last sync still waits for its render.
    bool rendering();
    // The clips of the last sync whose render failed, each on its track with why.
    std::vector<engine::SessionError> errors();
    // Deletes the renders in the folder's cache that no clip of the last sync plays.
    void prune(const std::filesystem::path& folder);

signals:
    void rendered();

private:
    struct Job {
        std::filesystem::path source;
        std::vector<core::WarpPoint> points;
        std::size_t frames = 0;
        engine::StretchMode mode = engine::StretchMode::poly;
        double sampleRate = 0.0;
        std::filesystem::path target;
        std::shared_ptr<std::atomic<bool>> cancel;
    };
    // A warped clip as the last sync saw it, the key of its render, empty while its onsets load, and why it has none.
    struct Plan {
        model::TrackId track;
        model::AudioClip clip;
        std::string key;
        std::string error;
    };
    void work(const std::stop_token& stop);

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::map<model::ClipId, Plan> plans_;
    std::map<std::string, Job> queue_;
    std::optional<std::string> inFlight_;
    std::shared_ptr<std::atomic<bool>> inFlightCancel_;
    std::set<std::string> ready_;
    std::map<std::string, std::string> failed_;
    // Declared last, so the thread stops before the members it reads go away.
    std::jthread worker_;
};

}  // namespace emerick::app
