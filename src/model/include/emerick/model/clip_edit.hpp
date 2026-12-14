#pragma once

#include <expected>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/model/document.hpp"

namespace emerick::model {

Ticks clipStart(const Clip& clip);
Ticks clipLength(const Clip& clip);
// Where the clip ends on the timeline, after its repeats when it loops.
Ticks clipEnd(const Clip& clip);
// The end of the last clip on any track.
Ticks projectEnd(const Document& document);

Clip moveClip(Clip clip, Ticks start);
// The copy gets a new id.
Clip duplicateClip(Clip clip, Ticks start);

// Each edit returns the edited clip or a message saying why the edit cannot happen. MIDI edits keep only the notes
// and events that start inside the clip, end a note held across a cut at the cut and drop note-offs whose note-on was
// cut.

// Moves the left edge to start and keeps the end and the material where they were on the timeline.
std::expected<Clip, std::string> trimStart(const Clip& clip, Ticks start, const core::TempoMap& tempo,
                                           double sampleRate);
std::expected<Clip, std::string> setLength(const Clip& clip, Ticks length);
// Loops a MIDI clip's content until length on the timeline, with a partial last repeat where it falls short; a length
// up to the content's own ends the loop. The content keeps its length.
std::expected<Clip, std::string> setLoopLength(const Clip& clip, Ticks length);
// The right part gets a new id. Splitting a looped clip turns the repeats on each side into the content they play.
std::expected<std::pair<Clip, Clip>, std::string> split(const Clip& clip, Ticks at, const core::TempoMap& tempo,
                                                        double sampleRate);

// Crossfades the audio clip with the clip on its track that overlaps its start, or else its end: the earlier clip
// fades out and the later one fades in over the overlap, both with equal power. Clips that hold the same audio over
// the overlap, as the caller's correlated test decides, fade linearly so their sum keeps its level.
using CorrelatedAudio = std::function<bool(const AudioClip& earlier, const AudioClip& later, Ticks overlap)>;
std::expected<void, std::string> crossfade(Track& track, const ClipId& id, const CorrelatedAudio& correlated = {});

// The takes of a group on a track, oldest first.
std::vector<const Clip*> takesOf(const Track& track, const TakeGroupId& group);
// The take of the group that plays, the newest one unmuted, or none when every take is muted.
const Clip* activeTake(const Track& track, const TakeGroupId& group);
// Plays the take and mutes the other takes of its group.
std::expected<void, std::string> activateTake(Track& track, const TakeGroupId& group, const ClipId& take);
// The group of the first take on the track that overlaps start to end, or an empty id when none does.
TakeGroupId overlappedTakeGroup(const Track& track, Ticks start, Ticks end);
// The take title of a take of a group, else the clip's own name, which can be empty.
std::string clipTitle(const Track& track, const Clip& clip);
// The take's name, else "Take N" by its place on the track.
std::string takeTitle(const Track& track, const Clip& take);
// Removes the other takes of the group and leaves the kept take as a plain clip that plays, named with its take title.
std::expected<void, std::string> keepTake(Track& track, const TakeGroupId& group, const ClipId& take);
// Removes the take. The newest take left plays when the removed take played, and a group down to one take dissolves.
std::expected<void, std::string> deleteTake(Track& track, const TakeGroupId& group, const ClipId& take);

}  // namespace emerick::model
