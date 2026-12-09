#include "emerick/model/part.hpp"

#include <algorithm>
#include <format>
#include <initializer_list>
#include <optional>
#include <ranges>

#include "emerick/core/lookup.hpp"

namespace emerick::model {

std::optional<PartRole> partRoleFromId(std::string_view id) {
    const auto* found = core::findEntry(kPartRoles, id, &PartRoleName::id);
    return found == nullptr ? std::nullopt : std::optional{found->role};
}

namespace {

const PartRoleName* partRoleName(PartRole role) { return core::findEntry(kPartRoles, role, &PartRoleName::role); }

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
        marker.follows.clear();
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

bool isPart(const std::vector<Marker>& markers, const MarkerId& id) {
    const auto found = std::ranges::find(markers, id, &Marker::id);
    return found != markers.end() && found->length > 0;
}

const PartIssueKindName& partIssueKind(PartIssueKind kind) {
    return *core::findEntry(kPartIssueKinds, kind, &PartIssueKindName::kind);
}

namespace {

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

EventMove moveForEvent(const std::vector<Marker>& markers, std::string_view event, const Marker* playing,
                       bool settled) {
    const auto move = partForEvent(markers, event, playing == nullptr ? std::nullopt : std::optional{playing->id});
    return {.move = move, .stays = move && playing != nullptr && move->to->id == playing->id && settled};
}

std::vector<const Marker*> parts(const Document& document) {
    return document.markers | std::views::filter([](const Marker& marker) { return marker.length > 0; }) |
           std::views::transform([](const Marker& marker) { return &marker; }) | std::ranges::to<std::vector>();
}

bool leavesFrom(const PartTrigger& trigger, const MarkerId& part) { return !trigger.from || trigger.from == part; }

bool isLive(const PartFollow& follow) { return follow.chance > 0; }

bool hasLiveFollow(const Marker& part) { return std::ranges::any_of(part.follows, isLive); }

namespace {

bool leavesBy(const Marker& part) {
    return std::ranges::any_of(part.follows,
                               [&](const PartFollow& follow) { return isLive(follow) && follow.to != part.id; });
}

std::optional<MarkerId> firstNonPart(const std::vector<Marker>& markers,
                                     std::initializer_list<std::optional<MarkerId>> ids) {
    for (const std::optional<MarkerId>& id : ids) {
        if (id && !isPart(markers, *id)) {
            return id;
        }
    }
    return std::nullopt;
}

std::vector<MarkerId> reachedFrom(const std::vector<const Marker*>& parts, const Marker& first) {
    std::vector<MarkerId> reached{first.id};
    std::vector<MarkerId> waiting{first.id};
    const auto reach = [&](const MarkerId& id) {
        if (!std::ranges::contains(reached, id)) {
            reached.push_back(id);
            waiting.push_back(id);
        }
    };
    while (!waiting.empty()) {
        const MarkerId from = waiting.back();
        waiting.pop_back();
        const Marker& source = **std::ranges::find(parts, from, [](const Marker* part) { return part->id; });
        for (const PartFollow& follow : source.follows) {
            if (isLive(follow)) {
                reach(follow.to);
                if (follow.via) {
                    reach(*follow.via);
                }
            }
        }
        for (const Marker* part : parts) {
            for (const PartTrigger& trigger : part->triggers) {
                if (leavesFrom(trigger, from)) {
                    reach(part->id);
                    if (trigger.via) {
                        reach(*trigger.via);
                    }
                }
            }
            if (source.role != PartRole::loop && part->at == source.at + source.length) {
                reach(part->id);
            }
        }
    }
    return reached;
}

}  // namespace

std::vector<PartIssue> partIssues(const Document& document) {
    const std::vector<const Marker*> parts = model::parts(document);
    std::vector<PartIssue> issues;
    if (parts.empty()) {
        return issues;
    }
    for (const Marker* part : parts) {
        if (part->length % document.tempo.ticksPerBar() != 0) {
            issues.push_back({.kind = PartIssueKind::length,
                              .part = part->id,
                              .message = std::format("{} lasts {}, make it whole bars", part->name,
                                                     document.tempo.durationText(part->length))});
        }
    }
    const Marker& first = **std::ranges::min_element(parts, {}, [](const Marker* part) { return part->at; });
    const std::vector<MarkerId> reached = reachedFrom(parts, first);
    for (const Marker* part : parts) {
        if (!std::ranges::contains(reached, part->id)) {
            issues.push_back(
                {.kind = PartIssueKind::unreachable,
                 .part = part->id,
                 .message = std::format("No trigger leads to {} from {}, add one", part->name, first.name)});
        }
    }
    for (const Marker* part : parts) {
        const bool left =
            leavesBy(*part) || std::ranges::any_of(parts, [&](const Marker* other) {
                return other != part && std::ranges::any_of(other->triggers, [&](const PartTrigger& trigger) {
                           return leavesFrom(trigger, part->id);
                       });
            });
        if (part->role == PartRole::loop && !left && parts.size() > 1) {
            issues.push_back({.kind = PartIssueKind::deadEnd,
                              .part = part->id,
                              .message = std::format("No trigger leaves the loop {}, add one", part->name)});
        }
    }
    for (const Marker* part : parts) {
        for (const PartTrigger& trigger : part->triggers) {
            const Marker* via = trigger.via ? findMarker(document, *trigger.via) : nullptr;
            if (via != nullptr && via->role != PartRole::fill) {
                issues.push_back({.kind = PartIssueKind::viaNotFill,
                                  .part = via->id,
                                  .message = std::format("{} plays {} on the way to {}, make {} a fill", trigger.event,
                                                         via->name, part->name, via->name)});
            }
        }
        for (const PartFollow& follow : part->follows) {
            const Marker* via = follow.via ? findMarker(document, *follow.via) : nullptr;
            const Marker* to = findMarker(document, follow.to);
            if (via != nullptr && to != nullptr && via->role != PartRole::fill) {
                issues.push_back({.kind = PartIssueKind::viaNotFill,
                                  .part = via->id,
                                  .message = std::format("{} plays {} on the way to {}, make {} a fill", part->name,
                                                         via->name, to->name, via->name)});
            }
        }
    }
    return issues;
}

std::expected<std::vector<Marker>, std::string> withTrigger(std::vector<Marker> markers, const MarkerId& to,
                                                            PartTrigger trigger) {
    if (trigger.event.empty()) {
        return std::unexpected("name the event");
    }
    if (const auto missing = firstNonPart(markers, {to, trigger.from, trigger.via})) {
        return std::unexpected("a trigger leads between parts, and " + missing->value + " is no part");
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

std::expected<std::vector<Marker>, std::string> withFollow(std::vector<Marker> markers, const MarkerId& part,
                                                           PartFollow follow) {
    if (const auto missing = firstNonPart(markers, {part, follow.to, follow.via})) {
        return std::unexpected("a follow action leads between parts, and " + missing->value + " is no part");
    }
    Marker& source = *std::ranges::find(markers, part, &Marker::id);
    std::erase_if(source.follows, [&](const PartFollow& other) { return other.to == follow.to; });
    source.follows.push_back(std::move(follow));
    return markers;
}

std::vector<Marker> withoutFollow(std::vector<Marker> markers, const MarkerId& part, const MarkerId& to) {
    if (const auto source = std::ranges::find(markers, part, &Marker::id); source != markers.end()) {
        std::erase_if(source->follows, [&](const PartFollow& follow) { return follow.to == to; });
    }
    return markers;
}

void keepTriggersOnParts(std::vector<Marker>& markers) {
    const std::vector<Marker> before = markers;
    const auto dropVia = [&](std::optional<MarkerId>& via) {
        if (via && !isPart(before, *via)) {
            via.reset();
        }
    };
    for (Marker& marker : markers) {
        if (marker.length == 0) {
            marker.triggers.clear();
            marker.follows.clear();
        }
        std::erase_if(marker.follows, [&](const PartFollow& follow) { return !isPart(before, follow.to); });
        std::ranges::for_each(marker.follows, [&](PartFollow& follow) { dropVia(follow.via); });
        std::erase_if(marker.triggers,
                      [&](const PartTrigger& trigger) { return trigger.from && !isPart(before, *trigger.from); });
        std::ranges::for_each(marker.triggers, [&](PartTrigger& trigger) { dropVia(trigger.via); });
    }
}

}  // namespace emerick::model
