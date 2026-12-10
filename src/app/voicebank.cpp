#include "emerick/app/voicebank.hpp"

#include <QFile>
#include <QStandardPaths>
#include <QStringList>
#include <QtEnvironmentVariables>
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <ranges>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "emerick/app/libraries.hpp"
#include "emerick/app/zip_archive.hpp"
#include "emerick/core/join.hpp"

namespace emerick::app {

namespace {

constexpr std::array<std::string_view, 4> kRootFiles{"dsconfig.yaml", "character.txt", "character.yaml", "oto.ini"};
constexpr std::string_view kVocoderFile = "vocoder.yaml";
constexpr int kSubbankDepth = 3;
constexpr int kConfigDepth = 2;
constexpr std::size_t kCompareChunk = std::size_t{64} << 10;
constexpr qint64 kMaxTextBytes = qint64{256} << 10;
constexpr qsizetype kMaxIdLength = 64;

std::vector<std::filesystem::path> entries(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> found;
    std::error_code failed;
    for (auto entry = std::filesystem::directory_iterator(folder, failed);
         !failed && entry != std::filesystem::directory_iterator(); entry.increment(failed)) {
        found.push_back(entry->path());
    }
    std::ranges::sort(found);
    return found;
}

bool isFile(const std::filesystem::path& path) {
    std::error_code ignored;
    return std::filesystem::is_regular_file(path, ignored);
}

bool isFolder(const std::filesystem::path& path) {
    std::error_code ignored;
    return std::filesystem::is_directory(path, ignored);
}

bool holdsOto(const std::filesystem::path& folder, int depth) {
    return isFile(folder / "oto.ini") ||
           (depth > 0 && std::ranges::any_of(entries(folder), [depth](const std::filesystem::path& entry) {
                return isFolder(entry) && holdsOto(entry, depth - 1);
            }));
}

bool isBankFile(const std::filesystem::path& entry) {
    return isFile(entry) && !entry.filename().string().starts_with('.');
}

std::optional<std::filesystem::path> findReadme(const std::filesystem::path& folder) {
    const std::vector<std::filesystem::path> files = entries(folder);
    const auto readme = std::ranges::find_if(files, [](const std::filesystem::path& file) {
        return isFile(file) &&
               QString::fromStdString(file.filename().string()).startsWith("readme", Qt::CaseInsensitive);
    });
    return readme == files.end() ? std::nullopt : std::optional{*readme};
}

bool isWrapper(const std::filesystem::path& entry) {
    const std::string name = entry.filename().string();
    return isFolder(entry) && name != "__MACOSX" && !name.starts_with('.');
}

void collectConfigFolders(const std::filesystem::path& folder, int depth, std::vector<std::filesystem::path>& found) {
    for (const std::filesystem::path& entry : entries(folder) | std::views::filter(isWrapper)) {
        if (isFile(entry / "dsconfig.yaml")) {
            found.push_back(entry);
        } else if (depth > 1) {
            collectConfigFolders(entry, depth - 1, found);
        }
    }
}

using FileSizes = std::vector<std::pair<std::filesystem::path, std::uintmax_t>>;

// The relative path and size of every file under folder, or nothing when a part of it cannot be read.
std::optional<FileSizes> fileSizes(const std::filesystem::path& folder) {
    FileSizes sizes;
    std::error_code failed;
    for (auto file = std::filesystem::recursive_directory_iterator(folder, failed);
         !failed && file != std::filesystem::recursive_directory_iterator(); file.increment(failed)) {
        if (file->is_regular_file(failed) && !failed) {
            sizes.emplace_back(file->path().lexically_relative(folder), file->file_size(failed));
        }
    }
    if (failed) {
        return std::nullopt;
    }
    std::ranges::sort(sizes);
    return sizes;
}

bool sameBytes(const std::filesystem::path& first, const std::filesystem::path& second) {
    std::ifstream one(first, std::ios::binary);
    std::ifstream other(second, std::ios::binary);
    if (!one || !other) {
        return false;
    }
    std::vector<char> left(kCompareChunk);
    std::vector<char> right(kCompareChunk);
    while (one && other) {
        one.read(left.data(), static_cast<std::streamsize>(left.size()));
        other.read(right.data(), static_cast<std::streamsize>(right.size()));
        if (one.gcount() != other.gcount() || !std::equal(left.begin(), left.begin() + one.gcount(), right.begin())) {
            return false;
        }
    }
    return one.eof() == other.eof();
}

std::optional<QString> readText(const std::filesystem::path& file) {
    QFile text(qs(file.string()));
    if (text.size() > kMaxTextBytes || !text.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    return decodeText(text.readAll());
}

// The value of a top-level key in character.txt (name=Miku) or character.yaml (name: "Miku").
std::optional<std::string> field(const std::optional<QString>& text, const QString& key, QChar separator) {
    if (!text) {
        return std::nullopt;
    }
    const QString prefix = key + separator;
    for (const QString& line : text->split('\n')) {
        if (line.startsWith(prefix, Qt::CaseInsensitive)) {
            QString value = line.mid(prefix.size()).trimmed();
            if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front()) {
                value = value.mid(1, value.size() - 2);
            }
            if (!value.isEmpty()) {
                return value.toStdString();
            }
        }
    }
    return std::nullopt;
}

// The first folder from folder down that holds one of files, stepping into a lone wrapping folder at each level.
template <std::size_t Count>
std::filesystem::path findRoot(const std::filesystem::path& folder, const std::array<std::string_view, Count>& files) {
    std::filesystem::path root = folder;
    while (std::ranges::none_of(files, [&](std::string_view file) { return isFile(root / file); })) {
        const auto wrapped = entries(root) | std::views::filter(isWrapper) | std::ranges::to<std::vector>();
        if (wrapped.size() != 1) {
            break;
        }
        root = wrapped.front();
    }
    return root;
}

}  // namespace

std::filesystem::path voiceFolder(const QString& profileFolder) {
    if (const QString folder = qEnvironmentVariable("EMERICK_VOICE_DIR"); !folder.isEmpty()) {
        return folder.toStdString();
    }
    return profileSubfolder(profileFolder, "voices", QStandardPaths::AppLocalDataLocation);
}

std::vector<std::filesystem::path> voiceRoots(const std::filesystem::path& bank) {
    if (isFile(bank / "dsconfig.yaml") || holdsOto(bank, kSubbankDepth)) {
        return {bank};
    }
    std::vector<std::filesystem::path> found;
    collectConfigFolders(bank, kConfigDepth, found);
    return found;
}

std::optional<Voice> readVoice(const std::filesystem::path& bank) {
    const std::vector<std::filesystem::path> roots = voiceRoots(bank);
    if (roots.size() != 1) {
        return std::nullopt;
    }
    const std::filesystem::path& folder = roots.front();
    const VoiceKind kind = isFile(folder / "dsconfig.yaml") ? VoiceKind::DiffSinger : VoiceKind::Utau;
    const std::optional<QString> yaml = readText(folder / "character.yaml");
    const std::optional<QString> txt = readText(folder / "character.txt");
    const auto read = [&](const QString& key) {
        return field(yaml, key, ':').or_else([&] { return field(txt, key, '='); });
    };
    const std::optional<std::filesystem::path> readme = findReadme(folder).or_else([&] { return findReadme(bank); });
    return Voice{.kind = kind,
                 .id = bank.filename().string(),
                 .name = read("name").value_or(bank.filename().string()),
                 .author = read("author").value_or(""),
                 .image = read("image").value_or(""),
                 .terms = readme ? readText(*readme).value_or(QString{}).toStdString() : "",
                 .folder = folder,
                 .bank = bank,
                 .vocoder = kind == VoiceKind::DiffSinger
                                ? field(readText(folder / "dsconfig.yaml"), "vocoder", ':').value_or("")
                                : ""};
}

std::filesystem::path findVoiceRoot(const std::filesystem::path& folder) {
    std::filesystem::path root = findRoot(folder, kRootFiles);
    // We keep the files beside a DiffSinger config folder, because its configs name models by paths that leave it.
    if (root != folder && isFile(root / "dsconfig.yaml") &&
        std::ranges::any_of(entries(root.parent_path()), isBankFile)) {
        return root.parent_path();
    }
    return root;
}

std::filesystem::path findVocoderRoot(const std::filesystem::path& folder) {
    std::filesystem::path root = findRoot(folder, std::array<std::string_view, 1>{kVocoderFile});
    if (!isFile(root / kVocoderFile)) {
        throw AppError("the vocoder package holds no vocoder.yaml");
    }
    return root;
}

std::vector<VocoderDownload> communityVocoders() {
    const std::string terms =
        "The OpenVPI team publishes this vocoder under the Creative Commons Attribution-NonCommercial-ShareAlike 4.0 "
        "license (https://creativecommons.org/licenses/by-nc-sa/4.0/): use it only for non-commercial work and credit "
        "OpenVPI. Read its notice at https://openvpi.github.io/vocoders/.";
    const std::string releases = "https://github.com/openvpi/vocoders/releases/download/";
    return {{.name = "pc_nsf_hifigan_44.1k_hop512_128bin_2025.02",
             .url = releases +
                    "pc-nsf-hifigan-44.1k-hop512-128bin-2025.02/pc_nsf_hifigan_44.1k_hop512_128bin_2025.02.oudep",
             .sha256 = "ba7d43142d41f6900c8264b5662ca7125a50feb8760bb8b9615c61a8f5e6902e",
             .terms = terms},
            {.name = "nsf_hifigan_44.1k_hop512_128bin_2024.02",
             .url = releases + "nsf-hifigan-44.1k-hop512-128bin-2024.02/nsf_hifigan_44.1k_hop512_128bin_2024.02.oudep",
             .sha256 = "ab949b2a6a85dd638888d03d8e9566fab5bffe18cc5377ec32a8d264d92feee2",
             .terms = terms}};
}

std::filesystem::path vocoderFolder(const std::filesystem::path& voicesFolder) {
    return voicesFolder / ".dependencies";
}

bool hasVocoder(const Voice& voice, const std::filesystem::path& vocoders) {
    return voice.vocoder.empty() || isFile(voice.folder / "dsvocoder" / kVocoderFile) ||
           isFile(vocoders / voice.vocoder / kVocoderFile);
}

Voice stageVoice(const std::filesystem::path& source, const std::filesystem::path& staging,
                 const std::atomic<bool>& stop) {
    if (isFolder(source)) {
        std::error_code failed;
        // We resolve the source first because skip_symlinks also skips a source folder reached through a link.
        const std::filesystem::path folder = std::filesystem::canonical(source, failed);
        if (failed) {
            throw AppError("cannot read " + source.string() + ": " + failed.message());
        }
        std::filesystem::copy(folder, staging / folder.filename(),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::skip_symlinks,
                              failed);
        if (failed) {
            throw AppError("cannot copy " + source.string() + ": " + failed.message());
        }
    } else if (isFile(source)) {
        extractZip(source, staging / source.stem(), stop);
    } else {
        throw AppError("there is no file or folder at " + source.string());
    }
    const std::filesystem::path bank = findVoiceRoot(staging);
    if (const std::vector<std::filesystem::path> roots = voiceRoots(bank); roots.size() > 1) {
        const auto names = roots | std::views::transform([&bank](const std::filesystem::path& root) {
                               return root.lexically_relative(bank).generic_string();
                           });
        throw AppError(source.filename().string() + " holds several voicebanks (" + core::join(names, ", ") +
                       "); install the folder of the one you want");
    }
    std::optional<Voice> voice = readVoice(bank);
    if (!voice) {
        throw AppError(source.filename().string() +
                       " holds no voicebank; a DiffSinger voice has dsconfig.yaml and a UTAU voice has oto.ini");
    }
    return *std::move(voice);
}

bool sameFiles(const std::filesystem::path& first, const std::filesystem::path& second) {
    const std::optional<FileSizes> sizes = fileSizes(first);
    return sizes && sizes == fileSizes(second) && std::ranges::all_of(*sizes, [&](const auto& file) {
               return sameBytes(first / file.first, second / file.first);
           });
}

std::string voiceId(const std::string& name) {
    QString id;
    for (const QChar letter : QString::fromStdString(name)) {
        if (letter.isLetterOrNumber()) {
            id += letter.toLower();
        } else if (!id.endsWith('-')) {
            id += '-';
        }
    }
    id.truncate(kMaxIdLength);
    while (id.endsWith('-')) {
        id.chop(1);
    }
    while (id.startsWith('-')) {
        id.remove(0, 1);
    }
    return id.isEmpty() ? "voice" : id.toStdString();
}

Json voiceJson(const Voice& voice) {
    return {{"kind", kVoiceKindNames.at(static_cast<std::size_t>(voice.kind))},
            {"id", voice.id},
            {"name", voice.name},
            {"author", voice.author},
            {"image", voice.image},
            {"terms", voice.terms},
            {"folder", voice.bank.string()}};
}

}  // namespace emerick::app
