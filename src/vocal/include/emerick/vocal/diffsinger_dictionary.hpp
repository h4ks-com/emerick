#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace emerick::vocal {

enum class PhonemeKind : std::uint8_t { Vowel, Glide, Consonant };

// A DiffSinger dictionary (dsdict.yaml): the kind of each phoneme symbol and the phonemes of each word, which keep
// only the symbols the dictionary lists. SP and AP are always vowels.
struct PhonemeDictionary {
    std::unordered_map<std::string, PhonemeKind> symbols;
    std::unordered_map<std::string, std::vector<std::string>> words;

    [[nodiscard]] bool knows(const std::string& symbol) const { return symbols.contains(symbol); }
    [[nodiscard]] bool isVowel(const std::string& symbol) const;
    [[nodiscard]] bool isGlide(const std::string& symbol) const;
};

// Throws SingError when yaml does not parse.
[[nodiscard]] PhonemeDictionary parseDictionary(std::string yaml);
[[nodiscard]] PhonemeDictionary readDictionary(const std::filesystem::path& file);

}  // namespace emerick::vocal
