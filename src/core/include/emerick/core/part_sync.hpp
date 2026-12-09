#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace emerick::core {

// When a change of part takes effect: at once, on the next beat or bar line, or at the end of the part that plays.
enum class PartSync : std::uint8_t { now, beat, bar, end };

struct PartSyncName {
    PartSync sync;
    std::string_view id;
    std::string_view title;
};

inline constexpr std::array kPartSyncs{
    PartSyncName{PartSync::now, "now", "now"}, PartSyncName{PartSync::beat, "beat", "on the beat"},
    PartSyncName{PartSync::bar, "bar", "on the bar"}, PartSyncName{PartSync::end, "end", "at the part end"}};

}  // namespace emerick::core
