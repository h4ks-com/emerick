#pragma once

#include <QObject>
#include <QThreadPool>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

#include "emerick/app/warp_clip.hpp"

namespace emerick::app {

// Analyzes each audio file once per sensitivity while it stays the same, and keeps the result for the session.
class OnsetCache : public QObject {
    Q_OBJECT

public:
    explicit OnsetCache(QObject* parent = nullptr) : QObject(parent) {}
    ~OnsetCache() override;
    OnsetCache(const OnsetCache&) = delete;
    OnsetCache& operator=(const OnsetCache&) = delete;
    OnsetCache(OnsetCache&&) = delete;
    OnsetCache& operator=(OnsetCache&&) = delete;

    // Analyzes the file on the calling thread unless it already has. Throws AppError when the file cannot be read.
    std::shared_ptr<const AudioOnsets> analyze(const std::filesystem::path& file, double sensitivity);
    // The file's onsets once analyzed, with an error when it cannot be read. Until then it returns nullptr, analyzes
    // the file on the pool and emits analyzed.
    std::shared_ptr<const AudioOnsets> analysis(const std::filesystem::path& file, double sensitivity);

signals:
    void analyzed();

private:
    // The file, its size and modification time, and the sensitivity.
    using Key = std::tuple<std::filesystem::path, quint64, qint64, double>;
    static Key keyOf(const std::filesystem::path& file, double sensitivity);

    std::mutex mutex_;
    // A null entry means the file is loading.
    std::map<Key, std::shared_ptr<const AudioOnsets>> files_;
    std::atomic<bool> stopping_{false};
    // Declared last, so the pool waits for running analyses before the map goes away.
    QThreadPool pool_;
};

}  // namespace emerick::app
