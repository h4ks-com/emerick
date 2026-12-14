#pragma once

#include <QObject>
#include <QThreadPool>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "emerick/app/onset_cache.hpp"
#include "emerick/core/warp_map.hpp"
#include "emerick/engine/session.hpp"
#include "emerick/model/document.hpp"

namespace emerick::app {

using ClipScope = std::function<bool(const model::TrackId& track, const model::ClipId& clip)>;

// Renders warped audio clips into <project>/cache/warp on a worker thread, one at a time, named by the content of the
// clip's file and how it warps, so a moved or copied project keeps them. A clip whose markers change drops its queued
// render and stops the one in progress.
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
    // render. A failed render stays failed while a clip still wants it, so only an edit that changes the render
    // retries it. A clip waits for its file's hash, and in auto mode for its onsets, and a sync after they land plans
    // it.
    void sync(const model::Document& document, const std::filesystem::path& folder, double sampleRate,
              OnsetCache& onsets);
    // The render the clip plays, or nullopt while it has none or plays its own file.
    std::optional<std::filesystem::path> renderedFile(const model::AudioClip& clip,
                                                      const std::filesystem::path& folder);
    // Whether a warped clip of the last sync in scope, or any when scope is empty, still waits for its render.
    bool rendering(const ClipScope& scope = {});
    // The clips of the last sync in scope whose render failed, each on its track with why.
    std::vector<engine::SessionError> errors(const ClipScope& scope = {});
    // Deletes the renders in the folder's cache that no clip of the last sync plays.
    void prune(const std::filesystem::path& folder);

signals:
    void rendered();
    void failed();
    void hashed();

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
    // A warped clip as the last sync saw it, the key of its render, empty while its hash or onsets load, and why it has
    // none.
    struct Plan {
        model::TrackId track;
        model::AudioClip clip;
        std::string key;
        std::string error;
    };
    // Each file version as its path, size and modification time.
    using FileVersion = std::tuple<std::filesystem::path, quint64, qint64>;
    // The sha256 of the file's bytes, empty when it does not read, or nullptr while a pool thread hashes it.
    std::shared_ptr<const std::string> digest(const std::filesystem::path& file);
    void work(const std::stop_token& stop);

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::map<model::ClipId, Plan> plans_;
    std::map<std::string, Job> queue_;
    std::optional<std::string> inFlight_;
    std::shared_ptr<std::atomic<bool>> inFlightCancel_;
    std::set<std::string> ready_;
    std::map<std::string, std::string> failed_;
    std::map<FileVersion, std::shared_ptr<const std::string>> digests_;
    // Declared last, so the threads stop before the members they read go away.
    QThreadPool hashing_;
    std::jthread worker_;
};

}  // namespace emerick::app
