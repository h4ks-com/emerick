#pragma once

#include <array>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

std::optional<core::PartSync> partSyncFromId(std::string_view id);
std::string_view partSyncId(core::PartSync sync);
std::string_view partSyncTitle(core::PartSync sync);

struct PartMove {
    const Marker* to;
    const PartTrigger* trigger;
};

// A trigger from the part that plays wins over one from any part.
std::optional<PartMove> partForEvent(const std::vector<Marker>& markers, std::string_view event,
                                     const std::optional<MarkerId>& playing);
// Replaces the part's trigger with the same event and from. Each event from a part leads to one part only.
std::expected<std::vector<Marker>, std::string> withTrigger(std::vector<Marker> markers, const MarkerId& to,
                                                            PartTrigger trigger);
std::vector<Marker> withoutTrigger(std::vector<Marker> markers, const MarkerId& to, std::string_view event,
                                   const std::optional<MarkerId>& from);
// Triggers only reference parts, so we drop the ones a marker edit leaves dangling.
void keepTriggersOnParts(std::vector<Marker>& markers);

}  // namespace emerick::model
