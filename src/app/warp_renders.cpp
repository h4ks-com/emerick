#include "emerick/app/warp_renders.hpp"

#include <QMetaObject>
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/app/audio_file.hpp"
#include "emerick/app/peak_levels.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/app/sha256.hpp"
#include "emerick/model/clip_warp.hpp"

namespace emerick::app {

namespace {

std::filesystem::path warpFolder(const std::filesystem::path& folder) { return folder / "cache" / "warp"; }

std::filesystem::path renderPath(const std::filesystem::path& folder, const std::string& key) {
    return warpFolder(folder) / (key + ".wav");
}

std::string renderKey(const std::string& digest, std::size_t frames, engine::StretchMode mode, double sampleRate,
                      const std::vector<core::WarpPoint>& points) {
    std::string text = std::format("{}\n{}\n{}\n{}", digest, frames, engine::stretchModeId(mode), sampleRate);
    for (const core::WarpPoint& point : points) {
        text += std::format("\n{:.3f} {:.3f}", point.source, point.target);
    }
    return sha256Hex(text);
}

}  // namespace

WarpRenders::WarpRenders(QObject* parent)
    : QObject(parent), worker_([this](const std::stop_token& stop) { work(stop); }) {}

WarpRenders::~WarpRenders() {
    worker_.request_stop();
    const std::scoped_lock lock(mutex_);
    if (inFlightCancel_) {
        *inFlightCancel_ = true;
    }
}

void WarpRenders::sync(const model::Document& document, const std::filesystem::path& folder, double sampleRate,
                       OnsetCache& onsets) {
    std::map<model::ClipId, Plan> plans;
    std::map<std::string, Job> jobs;
    std::set<std::string> ready;
    for (const model::Track& track : document.tracks) {
        for (const model::Clip& clip : track.clips) {
            const auto* audio = std::get_if<model::AudioClip>(&clip);
            if (audio == nullptr || audio->warp.empty()) {
                continue;
            }
            Plan& plan = plans[audio->id] = Plan{.track = track.id, .clip = *audio, .key = {}, .error = {}};
            const std::filesystem::path source = audioClipPath(*audio, folder);
            std::optional<engine::StretchMode> mode = engineMode(audio->stretchMode);
            if (!mode) {
                const auto analysis = onsets.analysis(source, kDefaultOnsetSensitivity);
                if (analysis == nullptr) {
                    continue;
                }
                if (!analysis->error.empty()) {
                    plan.error = analysis->error;
                    continue;
                }
                mode = analysis->recommended;
            }
            const auto digest = this->digest(source);
            if (digest == nullptr) {
                continue;
            }
            if (digest->empty()) {
                plan.error = "cannot read " + source.string();
                continue;
            }
            Job job{.source = source,
                    .points = model::warpPoints(*audio, document.tempo, sampleRate),
                    .frames = static_cast<std::size_t>(
                        std::max<core::Frames>(model::clipFrames(*audio, document.tempo, sampleRate), 0)),
                    .mode = *mode,
                    .sampleRate = sampleRate,
                    .target = {},
                    .cancel = std::make_shared<std::atomic<bool>>(false)};
            plan.key = renderKey(*digest, job.frames, job.mode, sampleRate, job.points);
            job.target = renderPath(folder, plan.key);
            if (std::error_code missing; std::filesystem::exists(job.target, missing)) {
                ready.insert(plan.key);
            } else {
                jobs.insert_or_assign(plan.key, std::move(job));
            }
        }
    }
    {
        const std::scoped_lock lock(mutex_);
        plans_ = std::move(plans);
        ready_ = std::move(ready);
        queue_.clear();
        std::erase_if(failed_, [&](const auto& failure) { return !jobs.contains(failure.first); });
        if (inFlight_ && !jobs.contains(*inFlight_)) {
            *inFlightCancel_ = true;
        }
        for (auto& [key, job] : jobs) {
            if (!failed_.contains(key) && (inFlight_ != key || *inFlightCancel_)) {
                queue_.insert_or_assign(key, std::move(job));
            }
        }
    }
    wake_.notify_one();
}

std::shared_ptr<const std::string> WarpRenders::digest(const std::filesystem::path& file) {
    const AudioStamp stamp = stampOf(file).value_or(AudioStamp{});
    const std::scoped_lock lock(mutex_);
    const auto [entry, added] = digests_.try_emplace(FileVersion{file, stamp.size, stamp.modified}, nullptr);
    if (!added) {
        return entry->second;
    }
    // NOLINTNEXTLINE(bugprone-exception-escape): running out of memory while hashing ends the process.
    hashing_.start([this, entry] {
        auto hashed = std::make_shared<const std::string>(sha256OfFile(std::get<0>(entry->first)).value_or(""));
        {
            const std::scoped_lock done(mutex_);
            entry->second = std::move(hashed);
        }
        QMetaObject::invokeMethod(this, &WarpRenders::hashed, Qt::QueuedConnection);
    });
    return nullptr;
}

std::optional<std::filesystem::path> WarpRenders::renderedFile(const model::AudioClip& clip,
                                                               const std::filesystem::path& folder) {
    const std::scoped_lock lock(mutex_);
    const auto plan = plans_.find(clip.id);
    if (plan == plans_.end() || plan->second.clip != clip || !ready_.contains(plan->second.key)) {
        return std::nullopt;
    }
    return renderPath(folder, plan->second.key);
}

bool WarpRenders::rendering(const ClipScope& scope) {
    const std::scoped_lock lock(mutex_);
    return std::ranges::any_of(plans_, [&](const auto& entry) {
        const Plan& plan = entry.second;
        return (!scope || scope(plan.track, entry.first)) && plan.error.empty() &&
               (plan.key.empty() || (!ready_.contains(plan.key) && !failed_.contains(plan.key)));
    });
}

std::vector<engine::SessionError> WarpRenders::errors(const ClipScope& scope) {
    const std::scoped_lock lock(mutex_);
    std::vector<engine::SessionError> found;
    for (const auto& [id, plan] : plans_) {
        if (scope && !scope(plan.track, id)) {
            continue;
        }
        const auto failure = failed_.find(plan.key);
        const std::string& error = plan.error.empty() && failure != failed_.end() ? failure->second : plan.error;
        if (!error.empty()) {
            found.push_back(
                {.trackId = plan.track.value,
                 .message = "cannot warp clip " + (plan.clip.name.empty() ? id.value : plan.clip.name) + ": " + error});
        }
    }
    return found;
}

void WarpRenders::prune(const std::filesystem::path& folder) {
    const std::scoped_lock lock(mutex_);
    std::set<std::string> kept;
    for (const auto& [id, plan] : plans_) {
        if (plan.key.empty() && plan.error.empty()) {
            return;
        }
        kept.insert(plan.key);
    }
    if (inFlight_) {
        kept.insert(*inFlight_);
    }
    std::error_code error;
    std::vector<std::filesystem::path> unused;
    for (const auto& entry : std::filesystem::directory_iterator(warpFolder(folder), error)) {
        const std::string name = entry.path().filename().string();
        if (!kept.contains(name.substr(0, name.find('.')))) {
            unused.push_back(entry.path());
        }
    }
    for (const std::filesystem::path& file : unused) {
        std::filesystem::remove(file, error);
    }
}

void WarpRenders::work(const std::stop_token& stop) {
    std::unique_lock lock(mutex_);
    while (wake_.wait(lock, stop, [this] { return !queue_.empty(); })) {
        auto picked = queue_.extract(queue_.begin());
        const std::string& key = picked.key();
        const Job job = std::move(picked.mapped());
        inFlight_ = key;
        inFlightCancel_ = job.cancel;
        lock.unlock();

        std::optional<std::string> failure;
        std::filesystem::path part = job.target;
        part += ".part";
        try {
            std::filesystem::create_directories(job.target.parent_path());
            if (!std::ofstream{part}) {
                throw AppError("cannot write " + part.string());
            }
            const AudioData audio = readAudio(job.source);
            const engine::Channels rendered =
                engine::renderWarped(audio.channels, job.points, job.frames, job.mode, job.sampleRate, *job.cancel);
            if (!*job.cancel) {
                writeWav(part, rendered, job.sampleRate);
                std::filesystem::rename(part, job.target);
            }
        } catch (const AppError& failed) {
            failure = failed.what();
        } catch (const std::filesystem::filesystem_error& failed) {
            failure = failed.what();
        }

        std::error_code leftover;
        std::filesystem::remove(part, leftover);
        lock.lock();
        inFlight_.reset();
        inFlightCancel_.reset();
        if (failure) {
            failed_.insert_or_assign(key, *failure);
            QMetaObject::invokeMethod(this, &WarpRenders::failed, Qt::QueuedConnection);
        } else if (!*job.cancel) {
            ready_.insert(key);
            QMetaObject::invokeMethod(this, &WarpRenders::rendered, Qt::QueuedConnection);
        }
    }
}

}  // namespace emerick::app
