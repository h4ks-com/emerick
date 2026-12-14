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
#include "emerick/model/clip_edit.hpp"

namespace emerick::app {

namespace {

model::ClipRef clipRefOf(const ProjectController& controller, const model::ClipId& id) {
    const std::optional<model::ClipRef> found = controller.project().findClip(id);
    if (!found) {
        throw AppError("no clip " + id.value + ", read the project state for clip ids");
    }
    return *found;
}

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

Json takeState(const model::Track& track, const model::TakeGroupId& group, const core::TempoMap& tempo) {
    const std::vector<const model::Clip*> takes = model::takesOf(track, group);
    const model::Clip* active = model::activeTake(track, group);
    Json entries = Json::array();
    std::size_t number = 0;
    for (const model::Clip* clip : takes) {
        Json entry = clipState(*clip, tempo);
        entry["take"] = model::clipId(*clip).value;
        entry["number"] = ++number;
        entry["active"] = clip == active;
        entries.push_back(std::move(entry));
    }
    return {{"group", group.value},
            {"track", track.id.value},
            {"start", takes.empty() ? 0 : model::clipStart(*takes.front())},
            {"active", active == nullptr ? Json(nullptr) : Json(model::clipId(*active).value)},
            {"takes", std::move(entries)}};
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
        const model::ClipRef found = clipRefOf(controller, clipParam(controller.project(), params));
        only = model::clipTakeGroup(*found.clip);
        tracks.push_back(found.track);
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
                groups.push_back(takeState(*track, group, document.tempo));
            }
        }
    }
    return {{"groups", std::move(groups)}};
}

// The group param names a take group, and the take param one of its takes, which is the take that plays by default.
// Without a group the clip param, or the selected clip, names the take.
TakeTarget resolveTake(const ProjectController& controller, const Nav& nav, const Json& params,
                       bool takeDefaultsToActive) {
    const model::Project& project = controller.project();
    if (!params.contains("group")) {
        const model::ClipId id = targetClips(controller, nav, params).front();
        const model::ClipRef found = clipRefOf(controller, id);
        const model::TakeGroupId& group = model::clipTakeGroup(*found.clip);
        if (group.empty()) {
            throw AppError("clip " + id.value + " is no take, run take.list for the takes of the project");
        }
        return {found.track, group, id};
    }
    const model::TakeGroupId group{param<std::string>(params, "group")};
    const model::Track* track = trackOfGroup(project.document(), group);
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

Json editTake(ProjectController& controller, const TakeTarget& target, const std::string& name, TakeEdit edit,
              bool groupSurvives) {
    requireMember(target);
    const model::TrackId trackId = target.track->id;
    controller.project().editTrack(trackId, name,
                                   [&](model::Track& track) { edit(track, target.group, target.take).value(); });
    const model::Track& track = *controller.project().track(trackId);
    if (groupSurvives && !model::takesOf(track, target.group).empty()) {
        return takeState(track, target.group, controller.project().document().tempo);
    }
    return {{"group", target.group.value}, {"track", trackId.value}, {"takes", Json::array()}};
}

std::vector<MenuChoice> takeChoices(const ProjectController& controller, const Nav& nav) {
    const auto selected = selectedClips(controller, nav);
    if (selected.empty()) {
        return {};
    }
    const model::ClipRef found = clipRefOf(controller, selected.front());
    const model::TakeGroupId& group = model::clipTakeGroup(*found.clip);
    std::vector<MenuChoice> choices;
    for (const model::Clip* clip : model::takesOf(*found.track, group)) {
        const std::string id = model::clipId(*clip).value;
        choices.push_back({.id = id,
                           .title = "Take " + std::to_string(choices.size() + 1),
                           .params = {{"group", group.value}, {"take", id}}});
    }
    return choices;
}

bool selectionIsTake(const ProjectController& controller, const Nav& nav) {
    const auto selected = selectedClips(controller, nav);
    return selected.size() == 1 && !model::clipTakeGroup(*clipRefOf(controller, selected.front()).clip).empty();
}

}  // namespace

void registerTakeActions(Registry& registry, ProjectController& controller, Nav& nav) {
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
         .appliesTo = [&controller, &nav](const Json&) { return selectionIsTake(controller, nav); },
         .schema = {{"properties", {{"group", {{"type", "string"}}}, {"take", {{"type", "string"}}}}}},
         .run =
             [&controller, &nav](const Json& params) {
                 return editTake(controller, resolveTake(controller, nav, params, false), "play take",
                                 model::activateTake, true);
             },
         .menus = {kClipContextMenu},
         .submenu = [&controller, &nav] { return takeChoices(controller, nav); },
         .current =
             [&controller, &nav](const Json&) {
                 const auto selected = selectedClips(controller, nav);
                 if (selected.empty()) {
                     return std::string{};
                 }
                 const model::ClipRef found = clipRefOf(controller, selected.front());
                 const model::Clip* active = model::activeTake(*found.track, model::clipTakeGroup(*found.clip));
                 return active == nullptr ? std::string{} : model::clipId(*active).value;
             }});
    registry.addAction(
        {.id = "take.keep",
         .title = "Keep this take",
         .description =
             "Keeps one take, by default the one that plays, deletes the other takes of its group and leaves "
             "the kept take as a plain clip. Without group the selected clip is the take to keep.",
         .aliases = {"keep take", "delete other takes"},
         .category = "Takes",
         .appliesTo = [&controller, &nav](const Json&) { return selectionIsTake(controller, nav); },
         .schema = {{"properties", {{"group", {{"type", "string"}}}, {"take", {{"type", "string"}}}}}},
         .run =
             [&controller, &nav](const Json& params) {
                 return editTake(controller, resolveTake(controller, nav, params, true), "keep take", model::keepTake,
                                 false);
             },
         .menus = {kClipContextMenu}});
    registry.addAction(
        {.id = "take.delete",
         .title = "Delete take",
         .description = "Deletes one take of a group. The newest take left plays when the deleted take played.",
         .aliases = {"remove take"},
         .category = "Takes",
         .schema = {{"required", {"group", "take"}},
                    {"properties", {{"group", {{"type", "string"}}}, {"take", {{"type", "string"}}}}}},
         .run = [&controller, &nav](const Json& params) {
             return editTake(controller, resolveTake(controller, nav, params, false), "delete take", model::deleteTake,
                             true);
         }});
}

}  // namespace emerick::app
