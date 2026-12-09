#include "emerick/model/part.hpp"

#include <algorithm>

#include "emerick/core/lookup.hpp"

namespace emerick::model {

std::optional<PartRole> partRoleFromId(std::string_view id) {
    const auto* found = core::findEntry(kPartRoles, id, &PartRoleName::id);
    return found == nullptr ? std::nullopt : std::optional{found->role};
}

namespace {

const PartRoleName* partRoleName(PartRole role) {
    const auto* const found = std::ranges::find(kPartRoles, role, &PartRoleName::role);
    return found == kPartRoles.end() ? nullptr : found;
}

}  // namespace

std::string_view partRoleId(PartRole role) {
    const auto* const name = partRoleName(role);
    return name == nullptr ? std::string_view{} : name->id;
}

std::string_view partRoleTitle(PartRole role) {
    const auto* const name = partRoleName(role);
    return name == nullptr ? std::string_view{} : name->title;
}

void setPartLength(Marker& marker, Ticks length) {
    marker.length = std::max<Ticks>(length, 0);
    if (marker.length == 0) {
        marker.role = PartRole::none;
    } else if (marker.role == PartRole::none) {
        marker.role = PartRole::loop;
    }
}

std::expected<Marker, std::string> withPartRole(const Marker& marker, PartRole role) {
    if (marker.length == 0 || role == PartRole::none) {
        return std::unexpected("give the marker a length first, with marker.setLength or a length or end");
    }
    Marker parted = marker;
    parted.role = role;
    return parted;
}

}  // namespace emerick::model
