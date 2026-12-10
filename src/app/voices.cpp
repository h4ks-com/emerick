#include "emerick/app/voices.hpp"

#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <functional>
#include <optional>
#include <ranges>
#include <string_view>
#include <system_error>
#include <utility>

#include "emerick/app/file_download.hpp"
#include "emerick/app/zip_archive.hpp"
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

// How a download lands: stage extracts the .zip into an empty folder on the worker thread and returns the folder of
// what it found there, and place moves that into the voice folder on the UI thread and returns what it installed.
struct Placement {
    std::function<std::filesystem::path(const std::filesystem::path& zip, const std::filesystem::path& target,
                                        const std::atomic<bool>& stop)>
        stage;
    std::function<Voices::Installation(const std::filesystem::path& staged)> place;
};

// UI thread: downloads one voicebank or vocoder .zip into a temporary folder, then extracts it there on a worker
// thread, which touches nothing but that folder.
class VoiceDownload : public QObject {
public:
    VoiceDownload(Voices& owner, QNetworkAccessManager& network, std::string key, std::string name, const QUrl& url,
                  const std::string& sha256, Placement placement)
        : owner_(owner),
          key_(std::move(key)),
          name_(std::move(name)),
          url_(url),
          placement_(std::move(placement)),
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
                staged_ = placement_.stage(zip, target, stop_);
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
            done({}, placement_.place(*staged_));
        } catch (const AppError& failed) {
            done(failed.what(), {});
        }
    }

    void done(const std::string& error, const Voices::Installation& installed) {
        staging_.remove();
        if (error.empty()) {
            owner_.finish(key_, installed);
        } else {
            owner_.fail(key_, {.name = name_, .error = error});
        }
    }

    Voices& owner_;
    std::string key_;
    std::string name_;
    QUrl url_;
    Placement placement_;
    QTemporaryDir staging_;
    std::unique_ptr<FileDownload> file_;
    std::unique_ptr<QThread> worker_;
    std::optional<std::filesystem::path> staged_;
    std::string workerError_;
    std::atomic<bool> stop_ = false;
};

Voices::Voices(const Registry& registry, std::filesystem::path folder, QUrl indexUrl,
               std::vector<VocoderDownload> vocoders, QObject* parent)
    : QObject(parent),
      folder_(std::move(folder)),
      vocoders_(std::move(vocoders)),
      catalog_(registry, network_, std::move(indexUrl)) {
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
    emit installedChanged();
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
    Json voices = Json::array();
    for (const Voice& voice : voices_) {
        voices.push_back(voiceState(voice));
    }
    return {{"folder", folder_.string()}, {"voices", voices}, {"downloads", downloads}};
}

Json Voices::voiceState(const Voice& voice) const {
    Json state = voiceJson(voice);
    if (voice.vocoder.empty()) {
        state["vocoder"] = nullptr;
        return state;
    }
    const auto known = std::ranges::find(vocoders_, voice.vocoder, &VocoderDownload::name);
    state["vocoder"] = {{"name", voice.vocoder},
                        {"installed", hasVocoder(voice, vocoderFolder(folder_))},
                        {"installable", known != vocoders_.end()},
                        {"terms", known == vocoders_.end() ? std::string{} : known->terms}};
    return state;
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

Voices::Installation Voices::importVoice(const std::filesystem::path& source, bool replace) {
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

Voices::Installation Voices::place(const Voice& staged, bool replace) {
    const std::string id = voiceId(staged.name);
    const std::filesystem::path target = folder_ / id;
    std::error_code failed;
    if (std::filesystem::exists(target, failed)) {
        if (!replace) {
            if (sameFiles(staged.bank, target)) {
                rescan();
                return {.id = id, .unchanged = true};
            }
            throw AppError("a voice " + id + " is installed already; pass replace: true to replace it");
        }
        std::filesystem::remove_all(target, failed);
    }
    if (!failed) {
        std::filesystem::rename(staged.bank, target, failed);
    }
    if (failed) {
        throw AppError("cannot move " + staged.name + " into place: " + failed.message());
    }
    rescan();
    return {.id = find(id).id};
}

void Voices::install(const std::string& key, const std::string& name, const QUrl& url, const std::string& sha256,
                     bool replace) {
    if (busy(key)) {
        throw AppError(name + " is downloading already");
    }
    createFolder();
    Placement placement{.stage = [](const std::filesystem::path& zip, const std::filesystem::path& target,
                                    const std::atomic<bool>& stop) { return stageVoice(zip, target, stop).bank; },
                        .place =
                            [this, replace](const std::filesystem::path& staged) {
                                const std::optional<Voice> voice = readVoice(staged);
                                if (!voice) {
                                    throw AppError(staged.filename().string() + " holds no voicebank any more");
                                }
                                return place(*voice, replace);
                            }};
    download(key, std::make_unique<VoiceDownload>(*this, network_, key, name, url, sha256, std::move(placement)));
}

std::string Voices::installVocoder(const Voice& voice) {
    if (voice.vocoder.empty()) {
        throw AppError(voice.id + " sings without a vocoder");
    }
    if (hasVocoder(voice, vocoderFolder(folder_))) {
        throw AppError("the vocoder " + voice.vocoder + " is installed already");
    }
    const auto known = std::ranges::find(vocoders_, voice.vocoder, &VocoderDownload::name);
    if (known == vocoders_.end()) {
        throw AppError("Emerick knows no download of the vocoder " + voice.vocoder + "; install it by hand into " +
                       (vocoderFolder(folder_) / voice.vocoder).string());
    }
    if (busy(known->name)) {
        throw AppError(known->name + " is downloading already");
    }
    createFolder();
    Placement placement{
        .stage =
            [](const std::filesystem::path& zip, const std::filesystem::path& target, const std::atomic<bool>& stop) {
                extractZip(zip, target, stop);
                return findVocoderRoot(target);
            },
        .place =
            [this, name = known->name](const std::filesystem::path& staged) {
                placeVocoder(staged, name);
                return Installation{.id = name};
            }};
    download(known->name, std::make_unique<VoiceDownload>(*this, network_, known->name, known->name,
                                                          QUrl(qs(known->url)), known->sha256, std::move(placement)));
    return known->name;
}

void Voices::placeVocoder(const std::filesystem::path& staged, const std::string& name) {
    const std::filesystem::path target = vocoderFolder(folder_) / name;
    std::error_code failed;
    std::filesystem::create_directories(target.parent_path(), failed);
    if (!failed) {
        std::filesystem::remove_all(target, failed);
    }
    if (!failed) {
        std::filesystem::rename(staged, target, failed);
    }
    if (failed) {
        throw AppError("cannot move the vocoder " + name + " into place: " + failed.message());
    }
    emit installedChanged();
    emit changed();
}

void Voices::download(const std::string& key, std::unique_ptr<VoiceDownload> started) {
    failed_.erase(key);
    installed_.erase(key);
    downloads_.emplace(key, std::move(started));
    emit changed();
}

Voices::Installation Voices::installedBy(const std::string& key) {
    if (const auto failed = failed_.find(key); failed != failed_.end()) {
        throw AppError(failed->second.error);
    }
    auto installed = installed_.extract(key);
    if (!installed) {
        throw AppError("nothing downloaded from " + key);
    }
    return installed.mapped();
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
    std::filesystem::remove_all(voice.bank, failed);
    rescan();
    if (failed) {
        throw AppError("cannot remove " + (folder_ / id).string() + ": " + failed.message());
    }
}

void Voices::finish(const std::string& key, Installation installed) {
    forget(key);
    installed_[key] = std::move(installed);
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
