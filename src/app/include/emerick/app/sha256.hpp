#pragma once

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QFile>
#include <QString>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace emerick::app {

inline std::string sha256Hex(std::string_view text) {
    return QCryptographicHash::hash(QByteArrayView(text.data(), static_cast<qsizetype>(text.size())),
                                    QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
}

// The sha256 of the file's bytes, or nullopt when it does not read.
inline std::optional<std::string> sha256OfFile(const std::filesystem::path& file) {
    QFile read(QString::fromStdString(file.string()));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!read.open(QIODevice::ReadOnly) || !hash.addData(&read)) {
        return std::nullopt;
    }
    return hash.result().toHex().toStdString();
}

}  // namespace emerick::app
