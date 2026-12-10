#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/core/issue_severity.hpp"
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

struct EventMove {
    std::optional<PartMove> move;
    // The event leads to the part that already plays while no other change waits, so it changes nothing.
    bool stays = false;

    // The move playback makes, if any.
    [[nodiscard]] const PartMove* moves() const { return move && !stays ? &*move : nullptr; }
};

// A trigger without from leaves every part.
bool leavesFrom(const PartTrigger& trigger, const MarkerId& part);

// A follow action with a chance can play, and one without is left out of the draw.
bool isLive(const PartFollow& follow);
bool hasLiveFollow(const Marker& part);

// What a game event does: playing is the part under the playhead, and settled says the transport plays with no part
// change waiting.
EventMove moveForEvent(const std::vector<Marker>& markers, std::string_view event, const Marker* playing, bool settled);

// The markers with a length, which are the parts of a dynamic song.
std::vector<const Marker*> parts(const Document& document);
bool isPart(const std::vector<Marker>& markers, const MarkerId& id);
// Whether the project is a dynamic song, which has at least one part.
bool hasParts(const Document& document);

enum class PartIssueKind : std::uint8_t { length, unreachable, deadEnd, viaNotFill, click };

struct PartIssueKindName {
    PartIssueKind kind;
    std::string_view id;
    core::IssueSeverity severity;
};

inline constexpr std::array kPartIssueKinds{
    PartIssueKindName{PartIssueKind::length, "length", core::IssueSeverity::medium},
    PartIssueKindName{PartIssueKind::unreachable, "unreachable", core::IssueSeverity::high},
    PartIssueKindName{PartIssueKind::deadEnd, "deadEnd", core::IssueSeverity::high},
    PartIssueKindName{PartIssueKind::viaNotFill, "viaNotFill", core::IssueSeverity::low},
    PartIssueKindName{PartIssueKind::click, "click", core::IssueSeverity::medium}};

const PartIssueKindName& partIssueKind(PartIssueKind kind);

struct PartIssue {
    PartIssueKind kind = PartIssueKind::length;
    MarkerId part;
    std::string message;
};

// The issues of a dynamic song that its markers show: a part that is not whole bars long, a part no trigger reaches
// from the first part, a loop no trigger or follow action leaves while other parts exist, and a via part that is not a
// fill. A part that plays once reaches the part that starts where it ends, since playback runs on into it, and a part
// reaches what its follow actions with a chance lead to.
std::vector<PartIssue> partIssues(const Document& document);
// Replaces the part's trigger with the same event and from. Each event from a part leads to one part only.
std::expected<std::vector<Marker>, std::string> withTrigger(std::vector<Marker> markers, const MarkerId& to,
                                                            PartTrigger trigger);
std::vector<Marker> withoutTrigger(std::vector<Marker> markers, const MarkerId& to, std::string_view event,
                                   const std::optional<MarkerId>& from);
// Replaces the part's follow action to the same part.
std::expected<std::vector<Marker>, std::string> withFollow(std::vector<Marker> markers, const MarkerId& part,
                                                           PartFollow follow);
std::vector<Marker> withoutFollow(std::vector<Marker> markers, const MarkerId& part, const MarkerId& to);
// Triggers and follow actions only reference parts, so we drop the ones a marker edit leaves dangling.
void keepTriggersOnParts(std::vector<Marker>& markers);

}  // namespace emerick::model
