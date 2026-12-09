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
        marker.triggers.clear();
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

std::optional<core::PartSync> partSyncFromId(std::string_view id) {
    const auto* found = core::findEntry(core::kPartSyncs, id, &core::PartSyncName::id);
    return found == nullptr ? std::nullopt : std::optional{found->sync};
}

std::string_view partSyncId(core::PartSync sync) {
    return std::ranges::find(core::kPartSyncs, sync, &core::PartSyncName::sync)->id;
}

std::string_view partSyncTitle(core::PartSync sync) {
    return std::ranges::find(core::kPartSyncs, sync, &core::PartSyncName::sync)->title;
}

namespace {

bool isPart(const std::vector<Marker>& markers, const MarkerId& id) {
    const auto found = std::ranges::find(markers, id, &Marker::id);
    return found != markers.end() && found->length > 0;
}

bool sameSource(const PartTrigger& trigger, std::string_view event, const std::optional<MarkerId>& from) {
    return trigger.event == event && trigger.from == from;
}

}  // namespace

std::optional<PartMove> partForEvent(const std::vector<Marker>& markers, std::string_view event,
                                     const std::optional<MarkerId>& playing) {
    std::optional<PartMove> fromAny;
    for (const Marker& marker : markers) {
        for (const PartTrigger& trigger : marker.triggers) {
            if (trigger.event != event) {
                continue;
            }
            if (playing && trigger.from == playing) {
                return PartMove{.to = &marker, .trigger = &trigger};
            }
            if (!trigger.from && !fromAny) {
                fromAny = PartMove{.to = &marker, .trigger = &trigger};
            }
        }
    }
    return fromAny;
}

std::expected<std::vector<Marker>, std::string> withTrigger(std::vector<Marker> markers, const MarkerId& to,
                                                            PartTrigger trigger) {
    if (trigger.event.empty()) {
        return std::unexpected("name the event");
    }
    for (const auto& part : {std::optional{to}, trigger.from, trigger.via}) {
        if (part && !isPart(markers, *part)) {
            return std::unexpected("a trigger leads between parts, and " + part->value + " is no part");
        }
    }
    for (const Marker& marker : markers) {
        const auto taken = std::ranges::find_if(
            marker.triggers, [&](const PartTrigger& other) { return sameSource(other, trigger.event, trigger.from); });
        if (marker.id != to && taken != marker.triggers.end()) {
            return std::unexpected("the event " + trigger.event + " already leads to " + marker.name +
                                   ", remove that trigger first");
        }
    }
    Marker& target = *std::ranges::find(markers, to, &Marker::id);
    std::erase_if(target.triggers,
                  [&](const PartTrigger& other) { return sameSource(other, trigger.event, trigger.from); });
    target.triggers.push_back(std::move(trigger));
    return markers;
}

std::vector<Marker> withoutTrigger(std::vector<Marker> markers, const MarkerId& to, std::string_view event,
                                   const std::optional<MarkerId>& from) {
    if (const auto target = std::ranges::find(markers, to, &Marker::id); target != markers.end()) {
        std::erase_if(target->triggers, [&](const PartTrigger& trigger) { return sameSource(trigger, event, from); });
    }
    return markers;
}

void keepTriggersOnParts(std::vector<Marker>& markers) {
    const std::vector<Marker> before = markers;
    for (Marker& marker : markers) {
        if (marker.length == 0) {
            marker.triggers.clear();
        }
        std::erase_if(marker.triggers,
                      [&](const PartTrigger& trigger) { return trigger.from && !isPart(before, *trigger.from); });
        for (PartTrigger& trigger : marker.triggers) {
            if (trigger.via && !isPart(before, *trigger.via)) {
                trigger.via.reset();
            }
        }
    }
}

}  // namespace emerick::model
