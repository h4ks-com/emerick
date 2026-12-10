#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cmudict.hpp"

namespace emerick::vocal {

struct GuessedWord {
    // CMUdict phonemes, lower case and without stress.
    std::vector<std::string> phonemes;
    // How the word was read, such as "spelled as street + lights" or "guessed from spelling".
    std::string how;
};

// Whether the voice sings every one of these CMUdict phonemes.
using Singable = std::function<bool(const std::vector<std::string>&)>;

// The text with curly apostrophes as ' and accented Latin letters as their base letter.
[[nodiscard]] std::string plainEnglish(std::string_view text);

// The text from its first letter to its last letter or apostrophe.
[[nodiscard]] std::string trimmedWord(std::string_view text);

// The pronunciation of a lower case English word that dictionary lacks, from the first of these that the voice
// can sing: a known stem with a suffix, two known words joined, or its spelling. Nothing when the word has no letters
// or none of them gives a singable pronunciation.
[[nodiscard]] std::optional<GuessedWord> guessWord(const CmuDict& dictionary, std::string_view word,
                                                   const Singable& singable);

}  // namespace emerick::vocal
