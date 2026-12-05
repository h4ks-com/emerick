#include "emerick/app/file_download.hpp"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <system_error>
#include <utility>

#include "emerick/app/registry.hpp"

namespace emerick::app {

namespace {

constexpr qint64 kProgressIntervalMs = 100;

}  // namespace

FileDownload::FileDownload(QNetworkAccessManager& network, const QUrl& url, std::filesystem::path file,
                           std::string name, std::string sha256, Handlers handlers)
    : path_(std::move(file)),
      name_(std::move(name)),
      sha256_(std::move(sha256)),
      handlers_(std::move(handlers)),
      file_(qs(path_.string())) {
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        throw AppError("cannot write " + path_.string() + ": " + file_.errorString().toStdString());
    }
    reply_ = network.get(QNetworkRequest(url));
    // The manager deletes its replies with itself, which can come before this download's deleteLater.
    reply_->setParent(this);
    connect(reply_, &QNetworkReply::readyRead, this, [this] { receive(); });
    connect(reply_, &QNetworkReply::finished, this, [this] { finished(); });
    progress_.start();
}

FileDownload::~FileDownload() { reply_->disconnect(this); }

qint64 FileDownload::total() const { return reply_->header(QNetworkRequest::ContentLengthHeader).toLongLong(); }

void FileDownload::cancel(std::string error) {
    error_ = std::move(error);
    reply_->abort();
}

void FileDownload::receive() {
    const QByteArray chunk = reply_->readAll();
    hash_.addData(chunk);
    received_ += chunk.size();
    if (file_.write(chunk) != chunk.size()) {
        cancel("cannot write " + path_.string() + ": " + file_.errorString().toStdString());
        return;
    }
    if (progress_.hasExpired(kProgressIntervalMs)) {
        progress_.restart();
        handlers_.progressed();
    }
}

void FileDownload::finished() {
    if (error_.empty() && reply_->error() != QNetworkReply::NoError) {
        error_ = "cannot download " + name_ + ": " + reply_->errorString().toStdString();
    }
    if (!error_.empty()) {
        fail(error_);
        return;
    }
    receive();
    if (!error_.empty()) {
        fail(error_);
        return;
    }
    file_.close();
    if (!sha256_.empty() && hash_.result().toHex().toStdString() != sha256_) {
        fail("the download of " + name_ + " does not match its sha256, so we deleted it; try again");
        return;
    }
    handlers_.done({});
}

void FileDownload::fail(const std::string& error) {
    file_.close();
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
    handlers_.done(error);
}

}  // namespace emerick::app
