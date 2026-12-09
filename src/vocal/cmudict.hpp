#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace emerick::vocal {

class CmuDict {
public:
    explicit CmuDict(std::string_view text);

    [[nodiscard]] std::optional<std::vector<std::string>> find(std::string_view word) const;

private:
    std::unordered_map<std::string, std::vector<std::string>> words_;
};

// The dictionary the app ships, read from its resource on first use. Throws SingError when it is missing.
[[nodiscard]] const CmuDict& bundledCmuDict();
// The dictionary for words in language, which is English or the default language of a voice with no language list;
// nothing for another language.
[[nodiscard]] const CmuDict* cmudictFor(const std::string& language);

}  // namespace emerick::vocal
