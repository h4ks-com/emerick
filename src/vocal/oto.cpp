#include "oto.hpp"

#include <QByteArray>
#include <QStringDecoder>
#include <QStringList>
#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

namespace {

using core::kMillisecondsPerSecond;
constexpr int kOtoFields = 6;
constexpr int kSemitonesPerOctave = 12;
constexpr std::array<char, 7> kNoteLetters{'C', 'D', 'E', 'F', 'G', 'A', 'B'};
constexpr std::array<int, 7> kNoteSemitones{0, 2, 4, 5, 7, 9, 11};

QString readText(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    const QByteArray data = QByteArray::fromStdString(bytes);
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8.decode(data);
    if (!utf8.hasError()) {
        return text;
    }
    QStringDecoder shiftJis("Shift_JIS");
    return shiftJis.isValid() ? QString(shiftJis.decode(data)) : QString::fromLatin1(data);
}

double seconds(const QString& milliseconds) { return milliseconds.trimmed().toDouble() / kMillisecondsPerSecond; }

void readOto(const std::filesystem::path& oto, UtauBank& bank) {
    const std::filesystem::path folder = oto.parent_path();
    for (const QString& line : readText(oto).split('\n')) {
        const qsizetype equals = line.indexOf('=');
        if (equals <= 0) {
            continue;
        }
        const QString file = line.left(equals).trimmed();
        const QStringList fields = line.mid(equals + 1).split(',');
        if (fields.size() < kOtoFields) {
            continue;
        }
        QString alias = fields[0].trimmed();
        if (alias.isEmpty()) {
            alias = file.left(file.lastIndexOf('.'));
        }
        OtoEntry entry{.alias = alias.toStdString(),
                       .file = folder / std::filesystem::path(file.toStdU16String()),
                       .offset = seconds(fields[1]),
                       .consonant = seconds(fields[2]),
                       .cutoff = seconds(fields[3]),
                       .preutterance = seconds(fields[4]),
                       .overlap = seconds(fields[5])};
        bank.aliases.try_emplace(entry.alias, std::move(entry));
    }
}

std::optional<int> midiNote(const QString& name) {
    if (name.isEmpty()) {
        return std::nullopt;
    }
    const auto* letter = std::ranges::find(kNoteLetters, name.front().toUpper().toLatin1());
    if (letter == kNoteLetters.end()) {
        return std::nullopt;
    }
    int semitone = kNoteSemitones[static_cast<std::size_t>(letter - kNoteLetters.begin())];
    qsizetype octaveAt = 1;
    if (name.size() > 1 && name[1] == '#') {
        ++semitone;
        octaveAt = 2;
    }
    bool valid = false;
    const int octave = name.mid(octaveAt).toInt(&valid);
    return valid ? std::optional((octave + 1) * kSemitonesPerOctave + semitone) : std::nullopt;
}

void readPrefixMap(const std::filesystem::path& file, UtauBank& bank) {
    for (const QString& line : readText(file).split('\n')) {
        const QStringList fields = line.split('\t');
        if (fields.size() < 3) {
            continue;
        }
        if (const std::optional<int> note = midiNote(fields[0].trimmed())) {
            bank.affixes[*note] =
                Affix{.prefix = fields[1].trimmed().toStdString(), .suffix = fields[2].trimmed().toStdString()};
        }
    }
}

}  // namespace

UtauBank readUtauBank(const std::filesystem::path& folder) {
    UtauBank bank;
    std::vector<std::filesystem::path> otos;
    std::error_code failed;
    for (std::filesystem::recursive_directory_iterator entry(folder, failed), end; !failed && entry != end;
         entry.increment(failed)) {
        if (entry->is_regular_file() && entry->path().filename() == "oto.ini") {
            otos.push_back(entry->path());
        }
    }
    std::ranges::sort(otos, {},
                      [](const std::filesystem::path& oto) { return std::pair(std::ranges::distance(oto), oto); });
    for (const std::filesystem::path& oto : otos) {
        readOto(oto, bank);
    }
    if (bank.aliases.empty()) {
        throw SingError("The folder " + folder.string() + " holds no UTAU voicebank with an oto.ini entry");
    }
    if (std::filesystem::is_regular_file(folder / "prefix.map", failed)) {
        readPrefixMap(folder / "prefix.map", bank);
    }
    return bank;
}

std::optional<OtoEntry> findAlias(const UtauBank& bank, const std::string& alias, int pitch) {
    if (const auto affix = bank.affixes.find(pitch); affix != bank.affixes.end()) {
        if (const auto found = bank.aliases.find(affix->second.prefix + alias + affix->second.suffix);
            found != bank.aliases.end()) {
            return found->second;
        }
    }
    if (const auto found = bank.aliases.find(alias); found != bank.aliases.end()) {
        return found->second;
    }
    return std::nullopt;
}

}  // namespace emerick::vocal
