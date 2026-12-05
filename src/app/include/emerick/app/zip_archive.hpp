#pragma once

#include <QByteArray>
#include <QString>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace emerick::app {

// The bytes as UTF-8 when they are valid UTF-8, else as Shift_JIS, the encoding of most Japanese UTAU files, or
// nothing when this Qt build cannot decode Shift_JIS.
std::optional<QString> decodeText(const QByteArray& bytes);

// Whether needed bytes fit in available bytes of free space with a margin left over for everything else.
bool fitsOnDisk(std::uint64_t needed, std::uint64_t available);

// Extracts every entry of the zip file into target, or throws AppError and leaves what it extracted so far. It refuses
// a zip with an entry that would land outside target, one whose entries need more space than the disk has, and an
// entry that unpacks to more than its declared size. It stops between entries and while writing once stop is set.
void extractZip(const std::filesystem::path& zip, const std::filesystem::path& target, const std::atomic<bool>& stop);

}  // namespace emerick::app
