#include "emerick/vocal/diffsinger_dictionary.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <utility>

#include "yaml_reading.hpp"

namespace emerick::vocal {

namespace {

constexpr std::array<std::pair<std::string_view, PhonemeKind>, 3> kKinds{{
    {"vowel", PhonemeKind::Vowel},
    {"semivowel", PhonemeKind::Glide},
    {"liquid", PhonemeKind::Glide},
}};

PhonemeKind kindOf(std::string_view type) {
    const auto* const found = std::ranges::find(kKinds, type, &std::pair<std::string_view, PhonemeKind>::first);
    return found == kKinds.end() ? PhonemeKind::Consonant : found->second;
}

PhonemeDictionary dictionaryOf(std::string& yaml, std::string_view source) {
    const ryml::Tree tree = parseYaml(yaml, source);
    const ryml::ConstNodeRef root = tree.crootref();
    PhonemeDictionary dictionary;
    const ryml::ConstNodeRef symbols = childAt(root, "symbols");
    if (symbols.readable() && symbols.is_seq()) {
        for (const ryml::ConstNodeRef entry : symbols.children()) {
            if (const std::optional<std::string> symbol = scalarAt(entry, "symbol")) {
                dictionary.symbols[*symbol] = kindOf(scalarAt(entry, "type").value_or(""));
            }
        }
    }
    dictionary.symbols["SP"] = PhonemeKind::Vowel;
    dictionary.symbols["AP"] = PhonemeKind::Vowel;
    if (!root.is_map()) {
        return dictionary;
    }
    // Some banks repeat the entries key, so we read every block of it.
    for (const ryml::ConstNodeRef entries : root.children()) {
        if (entries.key() != "entries" || !entries.is_seq()) {
            continue;
        }
        for (const ryml::ConstNodeRef entry : entries.children()) {
            const std::optional<std::string> grapheme = scalarAt(entry, "grapheme");
            if (!grapheme) {
                continue;
            }
            std::vector<std::string> phonemes = scalarsAt(entry, "phonemes");
            std::erase_if(phonemes, [&](const std::string& phoneme) { return !dictionary.knows(phoneme); });
            dictionary.words.insert_or_assign(*grapheme, std::move(phonemes));
        }
    }
    return dictionary;
}

}  // namespace

bool PhonemeDictionary::isVowel(const std::string& symbol) const {
    const auto found = symbols.find(symbol);
    return found != symbols.end() && found->second == PhonemeKind::Vowel;
}

bool PhonemeDictionary::isGlide(const std::string& symbol) const {
    const auto found = symbols.find(symbol);
    return found != symbols.end() && found->second == PhonemeKind::Glide;
}

PhonemeDictionary parseDictionary(std::string yaml) { return dictionaryOf(yaml, "the dictionary"); }

PhonemeDictionary readDictionary(const std::filesystem::path& file) {
    std::string yaml = readFile(file);
    return dictionaryOf(yaml, file.string());
}

}  // namespace emerick::vocal
