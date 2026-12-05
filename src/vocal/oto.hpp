#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>

namespace emerick::vocal {

// One oto.ini line, in seconds: the sample starts at offset, keeps its first consonant seconds unstretched and ends
// cutoff before the file end, or -cutoff after offset when cutoff is negative.
struct OtoEntry {
    std::string alias;
    std::filesystem::path file;
    double offset = 0.0;
    double consonant = 0.0;
    double cutoff = 0.0;
    double preutterance = 0.0;
    double overlap = 0.0;
};

// The prefix and suffix prefix.map adds to aliases sung at one pitch.
struct Affix {
    std::string prefix;
    std::string suffix;
};

struct UtauBank {
    std::unordered_map<std::string, OtoEntry> aliases;
    std::map<int, Affix> affixes;  // by MIDI note
};

// Every oto.ini of the bank, from its root and subbank folders, and its prefix.map; throws SingError when no oto.ini
// holds an entry.
[[nodiscard]] UtauBank readUtauBank(const std::filesystem::path& folder);

// The entry for the alias with the prefix.map affix of pitch, else for the alias as written.
[[nodiscard]] std::optional<OtoEntry> findAlias(const UtauBank& bank, const std::string& alias, int pitch);

}  // namespace emerick::vocal
