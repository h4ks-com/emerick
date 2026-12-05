#pragma once

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>
#include <filesystem>
#include <functional>
#include <string>

class QNetworkReply;

namespace emerick::app {

// UI thread: downloads url into file while hashing it, and checks the sha256 unless it is empty. It calls progressed
// at most every 100 ms, closes the file and then calls done once, with an empty error once the file is complete or
// with what went wrong after deleting the file.
class FileDownload : public QObject {
public:
    struct Handlers {
        std::function<void()> progressed;
        std::function<void(const std::string& error)> done;
    };

    FileDownload(QNetworkAccessManager& network, const QUrl& url, std::filesystem::path file, std::string name,
                 std::string sha256, Handlers handlers);
    ~FileDownload() override;
    FileDownload(const FileDownload&) = delete;
    FileDownload& operator=(const FileDownload&) = delete;
    FileDownload(FileDownload&&) = delete;
    FileDownload& operator=(FileDownload&&) = delete;

    [[nodiscard]] qint64 received() const { return received_; }
    // The size the server announced, or 0.
    [[nodiscard]] qint64 total() const;
    void cancel(std::string error);

private:
    void receive();
    void finished();
    void fail(const std::string& error);

    std::filesystem::path path_;
    std::string name_;
    std::string sha256_;
    Handlers handlers_;
    QFile file_;
    QCryptographicHash hash_{QCryptographicHash::Sha256};
    QNetworkReply* reply_ = nullptr;
    QElapsedTimer progress_;
    qint64 received_ = 0;
    std::string error_;
};

}  // namespace emerick::app
