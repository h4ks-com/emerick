#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace emerick::core {

enum class IssueSeverity : std::uint8_t { low, medium, high };
inline constexpr std::array<std::string_view, 3> kIssueSeverityNames{"low", "medium", "high"};

constexpr std::string_view severityName(IssueSeverity severity) {
    return kIssueSeverityNames.at(static_cast<std::size_t>(severity));
}

}  // namespace emerick::core
