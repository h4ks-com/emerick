#include "emerick/app/voices.hpp"

#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <optional>
#include <ranges>
#include <string_view>
#include <system_error>
#include <utility>

#include "emerick/app/file_download.hpp"
#include "emerick/core/join.hpp"

namespace emerick::app {

namespace {

std::filesystem::path pathOf(const QTemporaryDir& dir) { return dir.path().toStdString(); }

// Returns why we cannot extract the downloaded file, or nothing when it is a zip.
std::optional<std::string> unzippableReason(const std::filesystem::path& file, const QUrl& url) {
    std::string head(64, '\0');
    std::ifstream(file, std::ios::binary).read(head.data(), static_cast<std::streamsize>(head.size()));
    if (head.starts_with("PK")) {
        return std::nullopt;
    }
    const std::string link = url.toString().toStdString();
    constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";
    std::string_view text = head;
    if (text.starts_with(kByteOrderMark)) {
        text.remove_prefix(kByteOrderMark.size());
    }
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first != std::string_view::npos && text[first] == '<') {
        return link + " sends a web page; open it in a browser, download the voicebank there and import the .zip";
    }
    return link + " sends a file Emerick cannot open; download the voicebank as a .zip and import it";
}

}  // namespace

// UI thread: downloads one voicebank .zip into a temporary folder, then extracts it there on a worker thread, which
// touches nothing but that folder.
class VoiceDownload : public QObject {
public:
    VoiceDownload(Voices& owner, QNetworkAccessManager& network, std::string key, std::string name, const QUrl& url,
                  const std::string& sha256, bool replace)
        : owner_(owner),
          key_(std::move(key)),
          name_(std::move(name)),
          url_(url),
          replace_(replace),
          staging_(qs((owner.folder() / ".download-XXXXXX").string())) {
        if (!staging_.isValid()) {
            throw AppError("cannot create a temporary folder in " + owner.folder().string() + ": " +
                           staging_.errorString().toStdString());
        }
        file_ = std::make_unique<FileDownload>(
            network, url, zipPath(), name_, sha256,
            FileDownload::Handlers{.progressed = [this] { emit owner_.changed(); },
                                   .done = [this](const std::string& error) { downloaded(error); }});
    }
    VoiceDownload(const VoiceDownload&) = delete;
    VoiceDownload& operator=(const VoiceDownload&) = delete;
    VoiceDownload(VoiceDownload&&) = delete;
    VoiceDownload& operator=(VoiceDownload&&) = delete;

    ~VoiceDownload() override {
        stop_ = true;
        if (worker_) {
            worker_->disconnect(this);
            worker_->wait();
        }
    }

    [[nodiscard]] Json state() const {
        return {{"id", key_},
                {"name", name_},
                {"url", url_.toString().toStdString()},
                {"state", worker_ ? "extracting" : "downloading"},
                {"received", file_->received()},
                {"total", file_->total()},
                {"error", ""}};
    }

    void cancel() {
        if (worker_) {
            stop_ = true;
        } else {
            file_->cancel(cancelled());
        }
    }

private:
    [[nodiscard]] std::string cancelled() const { return "the install of " + name_ + " was cancelled"; }
    [[nodiscard]] std::filesystem::path zipPath() const { return pathOf(staging_) / (voiceId(name_) + ".zip"); }

    void downloaded(const std::string& error) {
        if (!error.empty()) {
            done(error, {});
            return;
        }
        const std::filesystem::path zip = zipPath();
        if (const std::optional<std::string> reason = unzippableReason(zip, url_)) {
            done(*reason, {});
            return;
        }
        const std::filesystem::path target = pathOf(staging_) / "extracted";
        // NOLINTNEXTLINE(bugprone-exception-escape): running out of memory while extracting ends the process.
        worker_.reset(QThread::create([this, zip, target] {
            try {
                staged_ = stageVoice(zip, target, stop_);
            } catch (const AppError& failed) {
                workerError_ = failed.what();
            } catch (const std::filesystem::filesystem_error& failed) {
                workerError_ = failed.what();
            }
        }));
        connect(worker_.get(), &QThread::finished, this, [this] { extracted(); });
        worker_->start();
        emit owner_.changed();
    }

    void extracted() {
        if (stop_) {
            done(cancelled(), {});
            return;
        }
        if (!workerError_.empty() || !staged_) {
            done(workerError_, {});
            return;
        }
        try {
            done({}, owner_.place(*staged_, replace_).id);
        } catch (const AppError& failed) {
            done(failed.what(), {});
        }
    }

    void done(const std::string& error, const std::string& voiceId) {
        staging_.remove();
        if (error.empty()) {
            owner_.finish(key_, voiceId);
        } else {
            owner_.fail(key_, {.name = name_, .error = error});
        }
    }

    Voices& owner_;
    std::string key_;
    std::string name_;
    QUrl url_;
    bool replace_;
    QTemporaryDir staging_;
    std::unique_ptr<FileDownload> file_;
    std::unique_ptr<QThread> worker_;
    std::optional<Voice> staged_;
    std::string workerError_;
    std::atomic<bool> stop_ = false;
};

Voices::Voices(const Registry& registry, std::filesystem::path folder, QUrl indexUrl, QObject* parent)
    : QObject(parent), folder_(std::move(folder)), catalog_(registry, network_, std::move(indexUrl)) {
    connect(&catalog_, &VoiceCatalog::changed, this, &Voices::changed);
    rescan();
}

Voices::~Voices() = default;

void Voices::rescan() {
    std::error_code failed;
    voices_.clear();
    for (const auto& entry : std::filesystem::directory_iterator(folder_, failed)) {
        if (entry.path().filename().string().starts_with('.')) {
            continue;
        }
        if (std::optional<Voice> voice = readVoice(entry.path())) {
            voices_.push_back(*std::move(voice));
        }
    }
    std::ranges::sort(voices_, {}, &Voice::id);
    emit changed();
}

const Voice& Voices::find(const std::string& id) const {
    const auto found = std::ranges::find(voices_, id, &Voice::id);
    if (found == voices_.end()) {
        throw AppError("no voice " + id + " is installed" +
                       (voices_.empty()
                            ? std::string{}
                            : "; pick one of " + core::join(voices_ | std::views::transform(&Voice::id), ", ")));
    }
    return *found;
}

Json Voices::listJson() const {
    Json downloads = Json::array();
    for (const auto& [key, download] : downloads_) {
        downloads.push_back(download->state());
    }
    for (const auto& [key, failed] : failed_) {
        downloads.push_back({{"id", key}, {"name", failed.name}, {"state", "failed"}, {"error", failed.error}});
    }
    return {{"folder", folder_.string()},
            {"voices", voices_ | std::views::transform(voiceJson) | std::ranges::to<Json::array_t>()},
            {"downloads", downloads}};
}

QVariantMap Voices::stateMap() const {
    Json state = listJson();
    state["catalog"] = catalog_.json();
    return toVariant(state).toMap();
}

void Voices::createFolder() const {
    std::error_code failed;
    std::filesystem::create_directories(folder_, failed);
    if (failed) {
        throw AppError("cannot create the voice folder " + folder_.string() + ": " + failed.message());
    }
}

Voice Voices::importVoice(const std::filesystem::path& source, bool replace) {
    createFolder();
    const QTemporaryDir staging(qs((folder_ / ".import-XXXXXX").string()));
    if (!staging.isValid()) {
        throw AppError("cannot create a temporary folder in " + folder_.string() + ": " +
                       staging.errorString().toStdString());
    }
    try {
        const std::atomic<bool> never = false;
        return place(stageVoice(source, pathOf(staging), never), replace);
    } catch (const std::filesystem::filesystem_error& failed) {
        throw AppError(std::string{"cannot import "} + source.string() + ": " + failed.what());
    }
}

Voice Voices::place(const Voice& staged, bool replace) {
    const std::string id = voiceId(staged.name);
    const std::filesystem::path target = folder_ / id;
    std::error_code failed;
    if (std::filesystem::exists(target, failed)) {
        if (!replace) {
            throw AppError("a voice " + id + " is installed already; pass replace: true to replace it");
        }
        std::filesystem::remove_all(target, failed);
    }
    if (!failed) {
        std::filesystem::rename(staged.folder, target, failed);
    }
    if (failed) {
        throw AppError("cannot move " + staged.name + " into place: " + failed.message());
    }
    rescan();
    return find(id);
}

void Voices::install(const std::string& key, const std::string& name, const QUrl& url, const std::string& sha256,
                     bool replace) {
    if (busy(key)) {
        throw AppError(name + " is downloading already");
    }
    createFolder();
    failed_.erase(key);
    installed_.erase(key);
    downloads_.emplace(key, std::make_unique<VoiceDownload>(*this, network_, key, name, url, sha256, replace));
    emit changed();
}

const Voice& Voices::installedBy(const std::string& key) {
    if (const auto failed = failed_.find(key); failed != failed_.end()) {
        throw AppError(failed->second.error);
    }
    auto installed = installed_.extract(key);
    if (!installed) {
        throw AppError("nothing downloaded from " + key);
    }
    return find(installed.mapped());
}

void Voices::cancel(const std::string& key) {
    if (failed_.erase(key) > 0) {
        emit changed();
        return;
    }
    const auto download = downloads_.find(key);
    if (download == downloads_.end()) {
        throw AppError(key + " is not downloading");
    }
    download->second->cancel();
}

void Voices::remove(const std::string& id) {
    const Voice& voice = find(id);
    std::error_code failed;
    std::filesystem::remove_all(voice.folder, failed);
    rescan();
    if (failed) {
        throw AppError("cannot remove " + (folder_ / id).string() + ": " + failed.message());
    }
}

void Voices::finish(const std::string& key, const std::string& voiceId) {
    forget(key);
    installed_[key] = voiceId;
    emit changed();
}

void Voices::fail(const std::string& key, FailedDownload failed) {
    forget(key);
    failed_[key] = std::move(failed);
    emit changed();
}

void Voices::forget(const std::string& key) {
    auto node = downloads_.extract(key);
    if (!node) {
        return;
    }
    // We are inside a slot of the download, so we delete it once that slot returns.
    node.mapped().release()->deleteLater();
}

}  // namespace emerick::app
