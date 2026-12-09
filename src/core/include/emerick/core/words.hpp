#pragma once

#include <algorithm>
#include <string_view>
#include <vector>

namespace emerick::core {

// The runs of text between ASCII whitespace.
[[nodiscard]] inline std::vector<std::string_view> words(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n";
    std::vector<std::string_view> found;
    while (!text.empty()) {
        const std::size_t begin = text.find_first_not_of(kSpace);
        if (begin == std::string_view::npos) {
            break;
        }
        text.remove_prefix(begin);
        const std::size_t end = std::min(text.find_first_of(kSpace), text.size());
        found.push_back(text.substr(0, end));
        text.remove_prefix(end);
    }
    return found;
}

}  // namespace emerick::core
