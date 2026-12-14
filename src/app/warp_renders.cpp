// The worker thread renders one queued warped clip at a time into the cache and tells the UI thread, which converts
// the tracks that play warped clips for the engine again.
#include "emerick/app/warp_renders.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <QMetaObject>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/registry.hpp"

namespace emerick::app {

namespace {

std::string fileStamp(const std::filesystem::path& file) {
    std::error_code failed;
    const auto size = std::filesystem::file_size(file, failed);
    const auto written = std::filesystem::last_write_time(file, failed);
    return failed ? std::string{} : std::format("{}:{}", size, written.time_since_epoch().count());
}

std::string onsetsKey(const std::filesystem::path& file, double sensitivity) {
    return std::format("{}\n{}\n{:.3f}", file.string(), fileStamp(file), sensitivity);
}

std::string sha256(const std::string& text) {
    return QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
}

engine::StretchMode engineMode(model::StretchMode mode, engine::StretchMode recommended) {
    switch (mode) {
        case model::StretchMode::poly:
            return engine::StretchMode::poly;
        case model::StretchMode::mono:
            return engine::StretchMode::mono;
        case model::StretchMode::slice:
            return engine::StretchMode::slice;
        case model::StretchMode::speed:
            return engine::StretchMode::speed;
        case model::StretchMode::automatic:
            return recommended;
    }
    return recommended;
}

template <typename Visit>
void forWarpedClips(const model::Document& document, bool audibleOnly, const Visit& visit) {
    for (const model::Track& track : document.tracks) {
        if (audibleOnly && track.mute) {
            continue;
        }
        for (const model::Clip& clip : track.clips) {
            if (const auto* audio = std::get_if<model::AudioClip>(&clip);
                audio != nullptr && !audio->warp.empty() && !(audibleOnly && audio->muted)) {
                visit(*audio);
            }
        }
    }
}

}  // namespace

model::StretchMode modelMode(engine::StretchMode mode) {
    switch (mode) {
        case engine::StretchMode::poly:
            return model::StretchMode::poly;
        case engine::StretchMode::mono:
            return model::StretchMode::mono;
        case engine::StretchMode::slice:
            return model::StretchMode::slice;
        case engine::StretchMode::speed:
            return model::StretchMode::speed;
    }
    return model::StretchMode::poly;
}

std::filesystem::path clipFile(const model::AudioClip& clip, const std::filesystem::path& folder) {
    const std::filesystem::path file{clip.file};
    return file.is_absolute() ? file : folder / file;
}

core::Frames clipFrames(const model::AudioClip& clip, const core::TempoMap& tempo, double sampleRate) {
    return tempo.ticksToFrames(clip.start + clip.length, sampleRate) - tempo.ticksToFrames(clip.start, sampleRate);
}

std::vector<engine::WarpPoint> warpPoints(const model::AudioClip& clip, const core::TempoMap& tempo,
                                          double sampleRate) {
    const double start = tempo.ticksToSeconds(clip.start);
    return clip.warp | std::views::transform([&](const model::WarpMarker& marker) {
               return engine::WarpPoint{
                   .source = marker.srcSec * sampleRate,
                   .target = (tempo.ticksToSeconds(clip.start + marker.tick) - start) * sampleRate};
           }) |
           std::ranges::to<std::vector>();
}

double timelineSeconds(const model::AudioClip& clip, const core::TempoMap& tempo, double sampleRate, double srcSec) {
    const double start = tempo.ticksToSeconds(clip.start);
    if (clip.warp.empty()) {
        return start + srcSec - (static_cast<double>(clip.sourceOffset) / sampleRate);
    }
    return start + (engine::targetAt(warpPoints(clip, tempo, sampleRate), srcSec * sampleRate) / sampleRate);
}

WarpRenders::WarpRenders(QObject* parent)
    : QObject(parent),
      worker_([this](const std::stop_token& stop) { work(stop); }),
      analyzer_([this](const std::stop_token& stop) { analyze(stop); }) {}

WarpRenders::~WarpRenders() {
    worker_.request_stop();
    cancel_ = true;
}

std::optional<WarpRenders::Wanted> WarpRenders::wanted(const model::AudioClip& clip, const core::TempoMap& tempo,
                                                       const std::filesystem::path& folder, double sampleRate) {
    if (clip.warp.empty()) {
        return std::nullopt;
    }
    Job job{.source = clipFile(clip, folder),
            .points = warpPoints(clip, tempo, sampleRate),
            .frames = static_cast<std::size_t>(std::max<core::Frames>(clipFrames(clip, tempo, sampleRate), 0)),
            .mode = clip.stretchMode,
            .sampleRate = sampleRate,
            .target = {}};
    std::string text = std::format("{}\n{}\n{}\n{}\n{}", job.source.string(), fileStamp(job.source), job.frames,
                                   model::stretchModeId(job.mode), sampleRate);
    for (const engine::WarpPoint& point : job.points) {
        text += std::format("\n{:.3f} {:.3f}", point.source, point.target);
    }
    std::string key = sha256(text);
    job.target = folder / "cache" / "warp" / (key + ".wav");
    return Wanted{.key = std::move(key), .job = std::move(job)};
}

std::optional<std::filesystem::path> WarpRenders::renderedFile(const model::AudioClip& clip,
                                                               const core::TempoMap& tempo,
                                                               const std::filesystem::path& folder, double sampleRate) {
    const std::optional<Wanted> wish = wanted(clip, tempo, folder, sampleRate);
    if (!wish) {
        return std::nullopt;
    }
    const std::scoped_lock lock(mutex_);
    if (ready_.contains(wish->key)) {
        return wish->job.target;
    }
    if (inFlight_ != wish->key && std::filesystem::exists(wish->job.target)) {
        ready_.insert(wish->key);
        return wish->job.target;
    }
    return std::nullopt;
}

void WarpRenders::sync(const model::Document& document, const std::filesystem::path& folder, double sampleRate) {
    std::map<std::string, Job> wishes;
    forWarpedClips(document, false, [&](const model::AudioClip& clip) {
        if (auto wish = wanted(clip, document.tempo, folder, sampleRate)) {
            wishes.insert_or_assign(std::move(wish->key), std::move(wish->job));
        }
    });
    {
        const std::scoped_lock lock(mutex_);
        queue_.clear();
        cancel_ = inFlight_.has_value() && !wishes.contains(*inFlight_);
        for (auto& [key, job] : wishes) {
            if (inFlight_ != key && !failed_.contains(key) && !ready_.contains(key)) {
                if (std::filesystem::exists(job.target)) {
                    ready_.insert(key);
                } else {
                    queue_.insert_or_assign(key, std::move(job));
                }
            }
        }
    }
    wake_.notify_one();
}

bool WarpRenders::rendering(const model::Document& document, const std::filesystem::path& folder, double sampleRate) {
    bool waiting = false;
    forWarpedClips(document, true, [&](const model::AudioClip& clip) {
        if (const auto wish = wanted(clip, document.tempo, folder, sampleRate)) {
            const std::scoped_lock lock(mutex_);
            waiting = waiting || (!ready_.contains(wish->key) && !failed_.contains(wish->key));
        }
    });
    return waiting;
}

std::string WarpRenders::error(const model::AudioClip& clip, const core::TempoMap& tempo,
                               const std::filesystem::path& folder, double sampleRate) {
    const auto wish = wanted(clip, tempo, folder, sampleRate);
    const std::scoped_lock lock(mutex_);
    const auto found = wish ? failed_.find(wish->key) : failed_.end();
    return found == failed_.end() ? std::string{} : found->second;
}

std::shared_ptr<const AudioOnsets> WarpRenders::analyzedOnsets(const std::filesystem::path& file, double sensitivity) {
    const std::string key = onsetsKey(file, sensitivity);
    {
        const std::scoped_lock lock(onsetsMutex_);
        if (const auto found = onsets_.find(key); found != onsets_.end()) {
            return found->second;
        }
        if (unreadable_.contains(key)) {
            return std::make_shared<const AudioOnsets>();
        }
        pending_.try_emplace(key, file, sensitivity);
    }
    analyze_.notify_one();
    return nullptr;
}

void WarpRenders::analyze(const std::stop_token& stop) {
    std::unique_lock lock(onsetsMutex_);
    while (analyze_.wait(lock, stop, [this] { return !pending_.empty(); })) {
        const std::string key = pending_.begin()->first;
        const auto [file, sensitivity] = pending_.begin()->second;
        lock.unlock();
        bool readable = true;
        try {
            static_cast<void>(onsets(file, sensitivity));
        } catch (const AppError&) {
            readable = false;
        }
        lock.lock();
        pending_.erase(key);
        if (!readable) {
            unreadable_.insert(key);
        }
        QMetaObject::invokeMethod(this, [this] { emit onsetsAnalyzed(); }, Qt::QueuedConnection);
    }
}

std::shared_ptr<const AudioOnsets> WarpRenders::onsets(const std::filesystem::path& file, double sensitivity) {
    const std::string key = onsetsKey(file, sensitivity);
    {
        const std::scoped_lock lock(onsetsMutex_);
        if (const auto found = onsets_.find(key); found != onsets_.end()) {
            return found->second;
        }
    }
    const AudioData audio = readAudio(file);
    auto found = std::make_shared<AudioOnsets>();
    found->sampleRate = audio.sampleRate;
    found->onsets = engine::detectOnsets(audio.channels, audio.sampleRate, {.sensitivity = sensitivity});
    const double seconds =
        audio.channels.empty() ? 0.0 : static_cast<double>(audio.channels.front().size()) / audio.sampleRate;
    found->recommended = engine::recommendMode(found->onsets, seconds);
    const std::scoped_lock lock(onsetsMutex_);
    return onsets_.insert_or_assign(key, std::move(found)).first->second;
}

void WarpRenders::render(const Job& job) {
    const AudioData audio = readAudio(job.source);
    const engine::StretchMode mode = engineMode(
        job.mode, job.mode == model::StretchMode::automatic ? onsets(job.source, kDefaultOnsetSensitivity)->recommended
                                                            : engine::StretchMode::poly);
    const engine::Channels rendered =
        engine::renderWarped(audio.channels, job.points, job.frames, mode, job.sampleRate, cancel_);
    if (cancel_) {
        return;
    }
    std::filesystem::create_directories(job.target.parent_path());
    std::filesystem::path part = job.target;
    part += ".part";
    writeWav(part, rendered, job.sampleRate);
    std::filesystem::rename(part, job.target);
}

void WarpRenders::work(const std::stop_token& stop) {
    std::unique_lock lock(mutex_);
    while (wake_.wait(lock, stop, [this] { return !queue_.empty(); })) {
        auto picked = queue_.extract(queue_.begin());
        const std::string& key = picked.key();
        const Job job = std::move(picked.mapped());
        inFlight_ = key;
        cancel_ = stop.stop_requested();
        lock.unlock();

        std::optional<std::string> failure;
        try {
            render(job);
        } catch (const AppError& failed) {
            failure = failed.what();
        } catch (const std::filesystem::filesystem_error& failed) {
            failure = failed.what();
        }

        lock.lock();
        inFlight_.reset();
        if (failure) {
            failed_.insert_or_assign(key, *failure);
        } else if (!cancel_) {
            ready_.insert(key);
        }
        QMetaObject::invokeMethod(this, [this] { emit rendered(); }, Qt::QueuedConnection);
    }
}

}  // namespace emerick::app
