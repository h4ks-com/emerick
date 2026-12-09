#pragma once

#include <array>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "emerick/model/document.hpp"

namespace emerick::model {

struct PartRoleName {
    PartRole role;
    std::string_view id;
    std::string_view title;
};

inline constexpr std::array kPartRoles{
    PartRoleName{PartRole::loop, "loop", "Loop"}, PartRoleName{PartRole::fill, "fill", "Fill"},
    PartRoleName{PartRole::stinger, "stinger", "Stinger"}, PartRoleName{PartRole::intro, "intro", "Intro"},
    PartRoleName{PartRole::ending, "ending", "Ending"}};

std::optional<PartRole> partRoleFromId(std::string_view id);
// A marker without a part role reads as the empty id.
std::string_view partRoleId(PartRole role);
std::string_view partRoleTitle(PartRole role);
// We keep the role matching the length: a new part plays as a loop and a point has no role.
void setPartLength(Marker& marker, Ticks length);
std::expected<Marker, std::string> withPartRole(const Marker& marker, PartRole role);

}  // namespace emerick::model
