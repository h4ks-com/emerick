#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "emerick/app/action_params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/app/project_state.hpp"
#include "emerick/app/track_rows.hpp"
#include "emerick/model/clip_edit.hpp"

namespace emerick::app {

namespace {

struct TakeTarget {
    const model::Track* track = nullptr;
    model::TakeGroupId group;
    model::ClipId take;
};

const model::Track* trackOfGroup(const model::Document& document, const model::TakeGroupId& group) {
    const auto found = std::ranges::find_if(
        document.tracks, [&](const model::Track& track) { return !model::takesOf(track, group).empty(); });
    return found == document.tracks.end() ? nullptr : &*found;
}

std::optional<TakeTarget> takeOfClip(const ProjectController& controller, const model::ClipId& id) {
    const std::optional<model::ClipRef> found = controller.project().findClip(id);
    if (!found || model::clipTakeGroup(*found->clip).empty()) {
        return std::nullopt;
    }
    return TakeTarget{found->track, model::clipTakeGroup(*found->clip), id};
}

std::optional<TakeTarget> selectedTake(const ProjectController& controller, const Nav& nav) {
    const auto selected = selectedClips(controller, nav);
    return selected.size() == 1 ? takeOfClip(controller, selected.front()) : std::nullopt;
}

Json groupState(const model::Track& track, const model::TakeGroupId& group, const core::TempoMap& tempo) {
    Json takes = Json::array();
    Json active;
    for (const TakeEntry& entry : takeEntries(track, group)) {
        Json take = clipState(*entry.clip, tempo);
        take["take"] = model::clipId(*entry.clip).value;
        take["title"] = entry.title;
        take["active"] = entry.active;
        if (entry.active) {
            active = take["take"];
        }
        takes.push_back(std::move(take));
    }
    return {{"group", group.value}, {"track", track.id.value}, {"active", active}, {"takes", std::move(takes)}};
}

std::vector<model::TakeGroupId> groupsOf(const model::Track& track) {
    std::vector<model::TakeGroupId> groups;
    for (const model::Clip& clip : track.clips) {
        const model::TakeGroupId& group = model::clipTakeGroup(clip);
        if (!group.empty() && !std::ranges::contains(groups, group)) {
            groups.push_back(group);
        }
    }
    return groups;
}

Json listTakes(const ProjectController& controller, const Json& params) {
    const model::Document& document = controller.project().document();
    std::vector<const model::Track*> tracks;
    std::optional<model::TakeGroupId> only;
    if (params.contains("clip")) {
        const std::optional<TakeTarget> target = takeOfClip(controller, clipParam(controller.project(), params));
        if (target) {
            only = target->group;
            tracks.push_back(target->track);
        }
    } else if (params.contains("track")) {
        tracks.push_back(controller.project().track(trackParam(controller.project(), params)));
    } else {
        std::ranges::transform(document.tracks, std::back_inserter(tracks),
                               [](const model::Track& track) { return &track; });
    }
    Json groups = Json::array();
    for (const model::Track* track : tracks) {
        for (const model::TakeGroupId& group : groupsOf(*track)) {
            if (!only || *only == group) {
                groups.push_back(groupState(*track, group, document.tempo));
            }
        }
    }
    return {{"groups", std::move(groups)}};
}

TakeTarget resolveTake(const ProjectController& controller, const Nav& nav, const Json& params,
                       bool takeDefaultsToActive) {
    if (!params.contains("group")) {
        const model::ClipId id = targetClips(controller, nav, params).front();
        const std::optional<TakeTarget> target = takeOfClip(controller, id);
        if (!target) {
            throw AppError("clip " + id.value + " is no take, run take.list for the takes of the project");
        }
        return *target;
    }
    const model::TakeGroupId group{param<std::string>(params, "group")};
    const model::Track* track = trackOfGroup(controller.project().document(), group);
    if (track == nullptr) {
        throw AppError("no take group " + group.value + ", run take.list for group ids");
    }
    if (params.contains("take")) {
        return {track, group, model::ClipId{param<std::string>(params, "take")}};
    }
    if (!takeDefaultsToActive) {
        throw AppError("pass take, the id of a take of group " + group.value);
    }
    const model::Clip* active = model::activeTake(*track, group);
    if (active == nullptr) {
        throw AppError("no take of group " + group.value + " plays, pass take");
    }
    return {track, group, model::clipId(*active)};
}

void requireMember(const TakeTarget& target) {
    const auto takes = model::takesOf(*target.track, target.group);
    if (std::ranges::none_of(takes, [&](const model::Clip* clip) { return model::clipId(*clip) == target.take; })) {
        throw AppError("clip " + target.take.value + " is no take of group " + target.group.value + ", run take.list");
    }
}

using TakeEdit = std::expected<void, std::string> (*)(model::Track&, const model::TakeGroupId&, const model::ClipId&);

Json editTake(ProjectController& controller, const TakeTarget& target, const std::string& name, TakeEdit edit) {
    requireMember(target);
    const model::TrackId trackId = target.track->id;
    controller.project().editTrack(trackId, name,
                                   [&](model::Track& track) { edit(track, target.group, target.take).value(); });
    const model::Track& track = *controller.project().track(trackId);
    return groupState(track, target.group, controller.project().document().tempo);
}

// A take's title comes from its place on the track, which deleting the other takes changes, so we name the kept clip.
Json keepTake(ProjectController& controller, const TakeTarget& target) {
    requireMember(target);
    const std::vector<TakeEntry> entries = takeEntries(*target.track, target.group);
    const std::string title = std::ranges::find_if(entries, [&](const TakeEntry& entry) {
                                  return model::clipId(*entry.clip) == target.take;
                              })->title;
    const model::TrackId trackId = target.track->id;
    controller.project().editTrack(trackId, "keep take", [&](model::Track& track) {
        model::keepTake(track, target.group, target.take).value();
        model::setClipName(
            *std::ranges::find_if(track.clips,
                                  [&](const model::Clip& clip) { return model::clipId(clip) == target.take; }),
            title);
    });
    return groupState(*controller.project().track(trackId), target.group, controller.project().document().tempo);
}

std::vector<MenuChoice> takeChoices(const ProjectController& controller, const Nav& nav) {
    const std::optional<TakeTarget> target = selectedTake(controller, nav);
    if (!target) {
        return {};
    }
    std::vector<MenuChoice> choices;
    for (const TakeEntry& entry : takeEntries(*target->track, target->group)) {
        const std::string id = model::clipId(*entry.clip).value;
        choices.push_back({.id = id, .title = entry.title, .params = {{"group", target->group.value}, {"take", id}}});
    }
    return choices;
}

}  // namespace

void registerTakeActions(Registry& registry, ProjectController& controller, Nav& nav) {
    const auto selectionIsTake = [&controller, &nav](const Json&) { return selectedTake(controller, nav).has_value(); };
    registry.addAction(
        {.id = "take.list",
         .title = "List takes",
         .description = "Lists the take groups of a track, or of the clip's group, with the take that plays in each. "
                        "Recording with the cycle on makes one group of the track's takes per recording.",
         .category = "Takes",
         .schema = {{"properties", {{"track", {{"type", "string"}}}, {"clip", {{"type", "string"}}}}}},
         .run = [&controller](const Json& params) { return listTakes(controller, params); }});
    registry.addAction(
        {.id = "take.setActive",
         .title = "Play take",
         .description = "Plays one take of a group and mutes the others. Without group the selected clip is the take.",
         .aliases = {"choose take", "switch take", "comp take"},
         .category = "Takes",
         .appliesTo = selectionIsTake,
         .schema = {{"properties", {{"group", {{"type", "string"}}}, {"take", {{"type", "string"}}}}}},
         .run =
             [&controller, &nav](const Json& params) {
                 return editTake(controller, resolveTake(controller, nav, params, false), "play take",
                                 model::activateTake);
             },
         .menus = {kClipContextMenu},
         .submenu = [&controller, &nav] { return takeChoices(controller, nav); },
         .current =
             [&controller, &nav](const Json&) {
                 const std::optional<TakeTarget> target = selectedTake(controller, nav);
                 const model::Clip* active = target ? model::activeTake(*target->track, target->group) : nullptr;
                 return active == nullptr ? std::string{} : model::clipId(*active).value;
             }});
    registry.addAction(
        {.id = "take.keep",
         .title = "Keep this take",
         .description =
             "Keeps one take, by default the one that plays, deletes the other takes of its group and leaves "
             "the kept take as a plain clip named with its take title. Without group the selected clip is the take to "
             "keep.",
         .aliases = {"keep take", "delete other takes"},
         .category = "Takes",
         .appliesTo = selectionIsTake,
         .schema = {{"properties", {{"group", {{"type", "string"}}}, {"take", {{"type", "string"}}}}}},
         .run = [&controller,
                 &nav](const Json& params) { return keepTake(controller, resolveTake(controller, nav, params, true)); },
         .menus = {kClipContextMenu}});
    registry.addAction({.id = "take.delete",
                        .title = "Delete take",
                        .description =
                            "Deletes one take of a group. The newest take left plays when the deleted take played. "
                            "Without group the selected clip is the take to delete.",
                        .aliases = {"remove take"},
                        .category = "Takes",
                        .appliesTo = selectionIsTake,
                        .schema = {{"properties", {{"group", {{"type", "string"}}}, {"take", {{"type", "string"}}}}}},
                        .run =
                            [&controller, &nav](const Json& params) {
                                return editTake(controller, resolveTake(controller, nav, params, false), "delete take",
                                                model::deleteTake);
                            },
                        .menus = {kClipContextMenu}});
}

}  // namespace emerick::app
