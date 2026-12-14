#include "emerick/app/onset_cache.hpp"

#include <QMetaObject>
#include <memory>
#include <utility>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/peak_levels.hpp"
#include "emerick/app/registry.hpp"

namespace emerick::app {

namespace {

AudioOnsets analyzeFile(const std::filesystem::path& file, double sensitivity, const std::atomic<bool>& stopping) {
    const AudioData audio = readAudio(file);
    AudioOnsets found{.onsets = engine::detectOnsets(audio.channels, audio.sampleRate,
                                                     {.sensitivity = sensitivity, .cancel = &stopping}),
                      .sampleRate = audio.sampleRate,
                      .error = {}};
    const double seconds =
        audio.channels.empty() ? 0.0 : static_cast<double>(audio.channels.front().size()) / audio.sampleRate;
    found.recommended = engine::recommendMode(found.onsets, seconds);
    return found;
}

}  // namespace

OnsetCache::~OnsetCache() { stopping_ = true; }

OnsetCache::Key OnsetCache::keyOf(const std::filesystem::path& file, double sensitivity) {
    const AudioStamp stamp = stampOf(file).value_or(AudioStamp{});
    return {file, stamp.size, stamp.modified, sensitivity};
}

std::shared_ptr<const AudioOnsets> OnsetCache::analyze(const std::filesystem::path& file, double sensitivity) {
    const Key key = keyOf(file, sensitivity);
    {
        const std::scoped_lock lock{mutex_};
        if (const auto found = files_.find(key);
            found != files_.end() && found->second && found->second->error.empty()) {
            return found->second;
        }
    }
    auto analyzed = std::make_shared<const AudioOnsets>(analyzeFile(file, sensitivity, stopping_));
    const std::scoped_lock lock{mutex_};
    files_.insert_or_assign(key, analyzed);
    return analyzed;
}

std::shared_ptr<const AudioOnsets> OnsetCache::analysis(const std::filesystem::path& file, double sensitivity) {
    const std::scoped_lock lock{mutex_};
    const auto [entry, added] = files_.try_emplace(keyOf(file, sensitivity), nullptr);
    if (!added) {
        return entry->second;
    }
    // NOLINTNEXTLINE(bugprone-exception-escape): running out of memory while analyzing ends the process.
    pool_.start([this, entry, file, sensitivity] {
        AudioOnsets found;
        try {
            found = analyzeFile(file, sensitivity, stopping_);
        } catch (const AppError& error) {
            found.error = error.what();
        }
        {
            const std::scoped_lock done{mutex_};
            entry->second = std::make_shared<const AudioOnsets>(std::move(found));
        }
        QMetaObject::invokeMethod(this, &OnsetCache::analyzed, Qt::QueuedConnection);
    });
    return nullptr;
}

}  // namespace emerick::app
