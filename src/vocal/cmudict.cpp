#include "cmudict.hpp"

#include <QFile>
#include <algorithm>
#include <cctype>
#include <ranges>
#include <utility>

#include "emerick/core/fuzzy.hpp"
#include "emerick/core/words.hpp"
#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

namespace {

constexpr const char* kBundledFile = ":/cmudict/cmudict.dict";

std::string withoutStress(std::string_view arpabet) {
    return core::toLower(arpabet | std::views::filter([](char letter) {
                             return std::isdigit(static_cast<unsigned char>(letter)) == 0;
                         }) |
                         std::ranges::to<std::string>());
}

}  // namespace

CmuDict::CmuDict(std::string_view text) {
    for (const auto line : text | std::views::split('\n')) {
        const std::string_view entry(line.begin(), line.end());
        const std::vector<std::string_view> parts = core::words(entry.substr(0, entry.find('#')));
        if (parts.size() < 2 || parts.front().starts_with(";;;") || parts.front().contains('(')) {
            continue;
        }
        words_.emplace(parts.front(), parts | std::views::drop(1) | std::views::transform(withoutStress) |
                                          std::ranges::to<std::vector>());
    }
}

std::optional<std::vector<std::string>> CmuDict::find(std::string_view word) const {
    const auto found = words_.find(std::string{word});
    if (found == words_.end()) {
        return std::nullopt;
    }
    return found->second;
}

const CmuDict& bundledCmuDict() {
    static const CmuDict dictionary = [] {
        QFile file(kBundledFile);
        if (!file.open(QIODevice::ReadOnly)) {
            throw SingError("the bundled English dictionary is missing");
        }
        const QByteArray bytes = file.readAll();
        return CmuDict(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    }();
    return dictionary;
}

const CmuDict* cmudictFor(const std::string& language) {
    return language.empty() || language == "en" ? &bundledCmuDict() : nullptr;
}

}  // namespace emerick::vocal
