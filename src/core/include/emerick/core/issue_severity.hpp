#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace emerick::core {

enum class IssueSeverity : std::uint8_t { low, medium, high };
inline constexpr std::array<std::string_view, 3> kIssueSeverityNames{"low", "medium", "high"};

}  // namespace emerick::core
