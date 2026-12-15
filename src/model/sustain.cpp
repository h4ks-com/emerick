#include "emerick/model/sustain.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "emerick/model/controls.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::model {

namespace {

constexpr int kPedalNumber = 64;
constexpr int kPedalDownFrom = 64;
constexpr int kDrumChannel = 10;

using Interval = std::pair<Ticks, Ticks>;

Ticks endOf(const Note& note) { return note.start + note.length; }

std::map<int, std::vector<Interval>> pedalsDown(const MidiClip& clip) {
    std::vector<const MidiEvent*> pedal;
    for (const MidiEvent& event : clip.events) {
        if (controlOf(event) == Control{ControlKind::controller, kPedalNumber}) {
            pedal.push_back(&event);
        }
    }
    std::ranges::stable_sort(pedal, {}, &MidiEvent::at);
    std::map<int, std::vector<Interval>> down;
    std::map<int, Ticks> since;
    for (const MidiEvent* event : pedal) {
        const int channel = (event->bytes[0] & 0x0F) + 1;
        const bool pressed = event->bytes.size() > 2 && event->bytes[2] >= kPedalDownFrom;
        if (pressed) {
            since.try_emplace(channel, event->at);
        } else if (const auto pressedAt = since.find(channel); pressedAt != since.end()) {
            down[channel].emplace_back(pressedAt->second, event->at);
            since.erase(pressedAt);
        }
    }
    for (const auto& [channel, at] : since) {
        down[channel].emplace_back(at, clip.length);
    }
    return down;
}

void holdUnderPedal(MidiClip& clip) {
    const auto down = pedalsDown(clip);
    for (Note& note : clip.notes) {
        const auto pedal = down.find(note.channel);
        if (pedal == down.end()) {
            continue;
        }
        const Ticks end = endOf(note);
        const auto held = std::ranges::find_if(
            pedal->second, [&](const Interval& interval) { return interval.first <= end && end < interval.second; });
        if (held != pedal->second.end()) {
            note.length = std::min(held->second, clip.length) - note.start;
        }
    }
    std::erase_if(clip.events, [](const MidiEvent& event) {
        return controlOf(event) == Control{ControlKind::controller, kPedalNumber};
    });
}

struct Cluster {
    Ticks at = 0;
    std::vector<Note*> notes;
};

std::vector<Cluster> clustersOf(std::vector<Note*> notes) {
    std::ranges::stable_sort(notes, {}, &Note::start);
    std::vector<Cluster> clusters;
    for (Note* note : notes) {
        if (clusters.empty() || note->start - clusters.back().at > kStruckTogether) {
            clusters.push_back({.at = note->start, .notes = {}});
        }
        clusters.back().notes.push_back(note);
    }
    return clusters;
}

void splitChordsAndBass(const std::vector<Cluster>& clusters, std::vector<Cluster>& chords,
                        std::vector<Cluster>& bass) {
    for (const Cluster& cluster : clusters) {
        if (cluster.notes.size() == 1) {
            bass.push_back({.at = cluster.at, .notes = {cluster.notes.front()}});
            continue;
        }
        const auto lowest = std::ranges::min_element(cluster.notes, {}, &Note::pitch);
        const auto rest =
            std::ranges::min(cluster.notes | std::views::filter([&](const Note* note) { return note != *lowest; }) |
                             std::views::transform(&Note::pitch));
        Cluster upper = cluster;
        if ((*lowest)->pitch + kSemitonesPerOctave <= rest) {
            std::erase(upper.notes, *lowest);
            bass.push_back({.at = cluster.at, .notes = {*lowest}});
        }
        chords.push_back(std::move(upper));
    }
}

void ringIntoNext(const std::vector<Cluster>& voice, Ticks overlap, Ticks clipLength) {
    for (const auto& [current, next] : std::views::zip(voice, voice | std::views::drop(1))) {
        for (Note* note : current.notes) {
            note->length = std::max<Ticks>(1, std::min(next.at + overlap, clipLength) - note->start);
        }
    }
}

void ringLegato(MidiClip& clip, Ticks overlap) {
    std::map<int, std::vector<Note*>> byChannel;
    for (Note& note : clip.notes) {
        byChannel[note.channel].push_back(&note);
    }
    for (auto& [channel, notes] : byChannel) {
        if (channel == kDrumChannel) {
            continue;
        }
        std::vector<Cluster> chords;
        std::vector<Cluster> bass;
        splitChordsAndBass(clustersOf(notes), chords, bass);
        ringIntoNext(chords, overlap, clip.length);
        ringIntoNext(bass, overlap, clip.length);
    }
}

void gapRepeatedPitches(MidiClip& clip, Ticks gap) {
    for (Note& note : clip.notes) {
        std::optional<Ticks> next;
        for (const Note& other : clip.notes) {
            if (other.channel == note.channel && other.pitch == note.pitch && other.start > note.start) {
                next = std::min(next.value_or(other.start), other.start);
            }
        }
        if (next && endOf(note) > *next - gap) {
            note.length = std::max<Ticks>(1, *next - gap - note.start);
        }
    }
}

}  // namespace

SustainResult bakeSustain(MidiClip& clip, const SustainOptions& options) {
    const std::vector<Note> before = clip.notes;
    const std::size_t eventsBefore = clip.events.size();
    if (options.mode == SustainMode::pedal) {
        holdUnderPedal(clip);
    } else {
        ringLegato(clip, options.overlap);
    }
    gapRepeatedPitches(clip, options.retriggerGap);
    return {.notesChanged = static_cast<std::size_t>(
                std::ranges::count_if(std::views::zip(before, clip.notes),
                                      [](const auto& pair) { return std::get<0>(pair) != std::get<1>(pair); })),
            .pedalEventsRemoved = eventsBefore - clip.events.size()};
}

}  // namespace emerick::model
