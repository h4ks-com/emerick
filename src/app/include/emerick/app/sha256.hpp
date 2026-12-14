#pragma once

#include <QByteArrayView>
#include <QCryptographicHash>
#include <string>
#include <string_view>

namespace emerick::app {

inline std::string sha256Hex(std::string_view text) {
    return QCryptographicHash::hash(QByteArrayView(text.data(), static_cast<qsizetype>(text.size())),
                                    QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
}

}  // namespace emerick::app
