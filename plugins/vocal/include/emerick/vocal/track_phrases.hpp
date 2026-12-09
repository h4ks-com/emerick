#pragma once

#include <string>
#include <vector>

#include "emerick/app/track_routes.hpp"
#include "emerick/app/variant.hpp"
#include "emerick/app/view_actions.hpp"
#include "emerick/core/time.hpp"
#include "emerick/model/document.hpp"
#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

inline constexpr const char* kVocalKind = "vocal";
inline constexpr app::RouteSections kVocalRoutes = app::kNotesToAudioRoutes;
inline constexpr const char* kVocalEditorComponent = "qrc:/qt/qml/Emerick/Vocal/VocalEditor.qml";
inline constexpr app::ActionKeys kPhrasesAction{"vocal.phrases", "List vocal phrases", "", ""};

[[nodiscard]] inline bool isVocal(const model::Track& track) { return track.kind == kVocalKind; }

// What a vocal track keeps in its data: the id of the voice that sings it, an optional language code and speaker, and
// the expression values that differ from their defaults.
struct VocalSettings {
    std::string voice;
    std::string language;
    std::string speaker;
    Expression expression;
};

[[nodiscard]] VocalSettings settingsOf(const model::Track& track);
[[nodiscard]] app::Json settingsJson(const VocalSettings& settings);

// A point of a clip's pitch offset curve, in ticks from the clip start.
struct PitchPoint {
    core::Ticks tick = 0;
    double cents = 0.0;
};

// Sorted by tick.
[[nodiscard]] std::vector<PitchPoint> pitchPointsOf(const model::MidiClip& clip);
[[nodiscard]] app::Json pitchPointsJson(const std::vector<PitchPoint>& points);
// The cents of a curve at tick, linear between its points and flat past its first and last; 0 for no points.
[[nodiscard]] double centsAt(const std::vector<PitchPoint>& points, core::Ticks tick);

// One phrase of a vocal track, ready to sing.
struct TrackPhrase {
    Phrase phrase;
    double start = 0.0;
    core::Ticks startTick = 0;
    core::Ticks endTick = 0;
};

// The phrases the notes of the track's unmuted clips sing at sampleRate, in the track's language, with each clip's
// pitch offset curve added between its points and held flat past its first and last points.
[[nodiscard]] std::vector<TrackPhrase> trackPhrases(const model::Track& track, const core::TempoMap& tempo,
                                                    int sampleRate);

// The phrase as the vocal editor draws it: its start and end ticks, its notes with their lyrics, and as pitch each
// stretch of line where the voice sounds, as points of tick and fractional MIDI note.
[[nodiscard]] app::Json phraseJson(const TrackPhrase& phrase, const std::vector<double>& line,
                                   const core::TempoMap& tempo);

// Each phrase of the track drawn with the pitch line its notes and pitch offset curves ask for.
[[nodiscard]] app::Json scorePhrasesJson(const model::Track& track, const core::TempoMap& tempo);

}  // namespace emerick::vocal
