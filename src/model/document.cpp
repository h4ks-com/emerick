#include "emerick/model/document.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "emerick/core/lookup.hpp"

namespace emerick::model {

std::optional<StretchMode> stretchModeFromId(std::string_view id) {
    const auto* const found = core::findEntry(kStretchModes, id, &StretchModeName::id);
    return found == nullptr ? std::nullopt : std::optional{found->mode};
}

std::string_view stretchModeId(StretchMode mode) {
    return std::ranges::find(kStretchModes, mode, &StretchModeName::mode)->id;
}

const ClipId& clipId(const Clip& clip) {
    return std::visit([](const auto& value) -> const ClipId& { return value.id; }, clip);
}

bool clipMuted(const Clip& clip) {
    return std::visit([](const auto& value) { return value.muted; }, clip);
}

void setClipMuted(Clip& clip, bool muted) {
    std::visit([muted](auto& value) { value.muted = muted; }, clip);
}

const std::string& clipName(const Clip& clip) {
    return std::visit([](const auto& value) -> const std::string& { return value.name; }, clip);
}

void setClipName(Clip& clip, std::string name) {
    std::visit([&name](auto& value) { value.name = std::move(name); }, clip);
}

const TakeGroupId& clipTakeGroup(const Clip& clip) {
    return std::visit([](const auto& value) -> const TakeGroupId& { return value.takeGroup; }, clip);
}

void setClipTakeGroup(Clip& clip, TakeGroupId group) {
    std::visit([&group](auto& value) { value.takeGroup = std::move(group); }, clip);
}

Track* findTrack(Document& document, const TrackId& id) {
    const auto found = std::ranges::find(document.tracks, id, &Track::id);
    return found == document.tracks.end() ? nullptr : &*found;
}

const Track* findTrack(const Document& document, const TrackId& id) {
    const auto found = std::ranges::find(document.tracks, id, &Track::id);
    return found == document.tracks.end() ? nullptr : &*found;
}

std::optional<ClipRef> findClip(const Document& document, const ClipId& id) {
    for (const Track& track : document.tracks) {
        const auto found = std::ranges::find(track.clips, id, [](const Clip& clip) { return clipId(clip); });
        if (found != track.clips.end()) {
            return ClipRef{&track, &*found};
        }
    }
    return std::nullopt;
}

std::vector<TrackId> busesFedBy(const Track& track) {
    std::vector<TrackId> buses = track.sends | std::views::transform(&Send::bus) | std::ranges::to<std::vector>();
    if (!track.outputBus.empty()) {
        buses.push_back(track.outputBus);
    }
    return buses;
}

bool reaches(const Document& document, const TrackId& from, const TrackId& to) {
    std::vector<TrackId> pending{from};
    std::set<TrackId> seen;
    while (!pending.empty()) {
        const TrackId at = pending.back();
        pending.pop_back();
        if (at == to) {
            return true;
        }
        const Track* track = findTrack(document, at);
        if (track != nullptr && seen.insert(at).second) {
            std::ranges::copy(busesFedBy(*track), std::back_inserter(pending));
        }
    }
    return false;
}

const Track* trackWithInsert(const Document& document, const InsertId& id) {
    const auto found = std::ranges::find_if(
        document.tracks, [&](const Track& track) { return std::ranges::contains(track.inserts, id, &Insert::id); });
    return found == document.tracks.end() ? nullptr : &*found;
}

std::optional<TrackId> insertOwner(const Document& document, const InsertId& id) {
    if (std::ranges::contains(document.master.inserts, id, &Insert::id)) {
        return TrackId{kMasterInsertOwner};
    }
    const Track* track = trackWithInsert(document, id);
    return track == nullptr ? std::nullopt : std::optional{track->id};
}

const std::vector<Insert>* insertsOf(const Document& document, const TrackId& owner) {
    if (owner.value == kMasterInsertOwner) {
        return &document.master.inserts;
    }
    const Track* track = findTrack(document, owner);
    return track == nullptr ? nullptr : &track->inserts;
}

const Marker* findMarker(const Document& document, const MarkerId& id) {
    const auto found = std::ranges::find(document.markers, id, &Marker::id);
    return found == document.markers.end() ? nullptr : &*found;
}

}  // namespace emerick::model
