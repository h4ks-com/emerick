#include "emerick/app/zip_archive.hpp"

#include <miniz.h>

#include <QStringDecoder>
#include <cstddef>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>

#include "emerick/app/path_access.hpp"
#include "emerick/app/registry.hpp"

namespace emerick::app {

namespace {

constexpr mz_uint16 kUtf8NamesFlag = 1U << 11U;
constexpr std::uint64_t kSpaceMarginBytes = std::uint64_t{100} << 20;
constexpr std::uint64_t kBytesPerMb = std::uint64_t{1} << 20;
constexpr const char* kStopped = "the extraction was stopped";

// Where one entry unpacks to, which takes no more than the entry declares.
struct Sink {
    std::ofstream file;
    std::uint64_t declared = 0;
    std::uint64_t written = 0;
    bool overran = false;
    const std::atomic<bool>* stop = nullptr;
};

std::size_t readAt(void* opaque, mz_uint64 offset, void* buffer, std::size_t size) {
    auto& file = *static_cast<std::ifstream*>(opaque);
    file.clear();
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(static_cast<char*>(buffer), static_cast<std::streamsize>(size));
    return static_cast<std::size_t>(file.gcount());
}

std::size_t writeAt(void* opaque, mz_uint64 /*offset*/, const void* buffer, std::size_t size) {
    auto& sink = *static_cast<Sink*>(opaque);
    if (sink.stop->load()) {
        return 0;
    }
    if (size > sink.declared - sink.written) {
        sink.overran = true;
        return 0;
    }
    sink.file.write(static_cast<const char*>(buffer), static_cast<std::streamsize>(size));
    sink.written += size;
    return sink.file ? size : 0;
}

class ZipReader {
public:
    explicit ZipReader(const std::filesystem::path& zip) : file_(zip, std::ios::binary) {
        std::error_code failed;
        const auto size = std::filesystem::file_size(zip, failed);
        if (!file_ || failed) {
            throw AppError("cannot read " + zip.string());
        }
        archive_.m_pRead = readAt;
        archive_.m_pIO_opaque = &file_;
        if (mz_zip_reader_init(&archive_, size, 0) == MZ_FALSE) {
            throw AppError(zip.filename().string() + " is not a zip file: " + lastError());
        }
    }
    ~ZipReader() { mz_zip_reader_end(&archive_); }
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;
    ZipReader(ZipReader&&) = delete;
    ZipReader& operator=(ZipReader&&) = delete;

    [[nodiscard]] mz_uint count() { return mz_zip_reader_get_num_files(&archive_); }
    [[nodiscard]] std::string lastError() { return mz_zip_get_error_string(mz_zip_get_last_error(&archive_)); }

    [[nodiscard]] mz_zip_archive_file_stat stat(mz_uint index) {
        mz_zip_archive_file_stat stat{};
        if (mz_zip_reader_file_stat(&archive_, index, &stat) == MZ_FALSE) {
            throw AppError("cannot read the zip's entry " + std::to_string(index) + ": " + lastError());
        }
        return stat;
    }

    [[nodiscard]] QString name(mz_uint index, mz_uint16 flags) {
        QByteArray bytes(static_cast<qsizetype>(mz_zip_reader_get_filename(&archive_, index, nullptr, 0)), '\0');
        mz_zip_reader_get_filename(&archive_, index, bytes.data(), static_cast<mz_uint>(bytes.size()));
        bytes.chop(1);
        if ((flags & kUtf8NamesFlag) != 0) {
            return QString::fromUtf8(bytes);
        }
        return decodeText(bytes).value_or(QString::fromLatin1(bytes));
    }

    void extract(mz_uint index, const std::filesystem::path& file, std::uint64_t declared,
                 const std::atomic<bool>& stop) {
        Sink sink{.file = std::ofstream(file, std::ios::binary), .declared = declared, .stop = &stop};
        if (sink.file && mz_zip_reader_extract_to_callback(&archive_, index, writeAt, &sink, 0) != MZ_FALSE) {
            return;
        }
        if (stop.load()) {
            throw AppError(kStopped);
        }
        if (sink.overran) {
            throw AppError(file.filename().string() + " unpacks to more than the zip declares, so we refuse the zip");
        }
        throw AppError("cannot extract " + file.filename().string() + ": " + lastError());
    }

private:
    std::ifstream file_;
    mz_zip_archive archive_{};
};

}  // namespace

std::optional<QString> decodeText(const QByteArray& bytes) {
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8.decode(bytes);
    if (!utf8.hasError()) {
        return text;
    }
    QStringDecoder shiftJis("Shift_JIS");
    if (!shiftJis.isValid()) {
        return std::nullopt;
    }
    return QString(shiftJis.decode(bytes));
}

bool fitsOnDisk(std::uint64_t needed, std::uint64_t available) {
    return needed <= available && available - needed >= kSpaceMarginBytes;
}

void extractZip(const std::filesystem::path& zip, const std::filesystem::path& target, const std::atomic<bool>& stop) {
    ZipReader reader(zip);
    std::uint64_t needed = 0;
    for (mz_uint index = 0; index < reader.count(); ++index) {
        const std::uint64_t size = reader.stat(index).m_uncomp_size;
        needed = size > std::numeric_limits<std::uint64_t>::max() - needed ? std::numeric_limits<std::uint64_t>::max()
                                                                           : needed + size;
    }
    std::error_code failed;
    std::filesystem::create_directories(target, failed);
    const std::filesystem::space_info space = std::filesystem::space(target, failed);
    if (failed) {
        throw AppError("cannot create " + target.string() + ": " + failed.message());
    }
    if (!fitsOnDisk(needed, space.available)) {
        throw AppError(zip.filename().string() + " unpacks to " + std::to_string(needed / kBytesPerMb) +
                       " MB, more than the " + std::to_string(space.available / kBytesPerMb) +
                       " MB free beside the voices");
    }
    const std::filesystem::path root = std::filesystem::canonical(target, failed);
    if (failed) {
        throw AppError("cannot read " + target.string() + ": " + failed.message());
    }
    for (mz_uint index = 0; index < reader.count(); ++index) {
        if (stop.load()) {
            throw AppError(kStopped);
        }
        const mz_zip_archive_file_stat stat = reader.stat(index);
        const QString name = reader.name(index, stat.m_bit_flag);
        const std::filesystem::path relative = QString(name).replace('\\', '/').toStdU16String();
        const std::optional<std::filesystem::path> destination =
            relative.has_root_path() ? std::nullopt : pathInside(root / relative, root);
        if (!destination) {
            throw AppError("the zip entry " + name.toStdString() + " points outside its folder, so we refuse the zip");
        }
        if (*destination->lexically_relative(root).begin() == "__MACOSX") {
            continue;
        }
        const bool folder = stat.m_is_directory != MZ_FALSE;
        std::filesystem::create_directories(folder ? *destination : destination->parent_path(), failed);
        if (failed) {
            throw AppError("cannot create " + destination->string() + ": " + failed.message());
        }
        if (folder) {
            continue;
        }
        if (stat.m_is_encrypted != MZ_FALSE || stat.m_is_supported == MZ_FALSE) {
            throw AppError("cannot extract " + name.toStdString() +
                           ", which is encrypted or packed in a way we cannot read");
        }
        reader.extract(index, *destination, stat.m_uncomp_size, stop);
    }
}

}  // namespace emerick::app
