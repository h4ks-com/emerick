#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "emerick/app/automation_params.hpp"
#include "emerick/app/microphone_access.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/core/part_sync.hpp"
#include "emerick/engine/audio_backend.hpp"
#include "emerick/engine/engine.hpp"
#include "emerick/engine/midi_backend.hpp"
#include "emerick/engine/session.hpp"
#include "emerick/model/document.hpp"
#include "emerick/model/part.hpp"

namespace emerick::app {

float gainFromDb(double db);

inline constexpr const char* kPanLawSetting = "audio.panLaw";

struct NamedPanLaw {
    engine::PanLaw law;
    const char* name;
};

inline constexpr std::array kPanLaws{
    NamedPanLaw{engine::PanLaw::compensated, "-3 dB compensated"}, NamedPanLaw{engine::PanLaw::zeroDb, "0 dB"},
    NamedPanLaw{engine::PanLaw::constantPower, "-3 dB constant power"},
    NamedPanLaw{engine::PanLaw::compromise, "-4.5 dB"}, NamedPanLaw{engine::PanLaw::linear, "-6 dB linear"}};

// A registry without the setting plays the default law.
engine::PanLaw panLawFromSettings(const Registry& registry);

// The file a warped clip plays in place of its own, once it has one.
using RenderedClipFile = std::function<std::optional<std::filesystem::path>(const model::AudioClip&)>;

// The building blocks a TrackType's toEngine starts from.
engine::Track audioEngineTrack(const model::Track& track, const std::filesystem::path& folder,
                               const RenderedClipFile& rendered = {});
engine::Track midiEngineTrack(const model::Track& track);
engine::Track busEngineTrack(const model::Track& track);

// Each track's TrackType::toEngine result while the track, the tempo and the folder stay the same. A settings change
// must clear it, since toEngine may read settings.
struct EngineTrackCache {
    struct Entry {
        model::Track source;
        engine::Track converted;
    };
    core::TempoMap tempo;
    std::filesystem::path folder;
    std::map<std::string, Entry> tracks;
};

// Each track plays through its TrackType; a kind without one stays silent. Relative clip files resolve against the
// project folder, and takes go to <folder>/audio. With a cache, only the tracks that changed since the last call
// convert again. The game parameters start at the values gameValue gives, and the overload without it starts them at
// their defaults.
using GameValueOf = std::function<double(const model::GameParam&)>;
double defaultGameValue(const model::GameParam& param);
engine::Session toSession(const model::Document& document, const Registry& registry,
                          const std::filesystem::path& folder, EngineTrackCache& cache,
                          const GameValueOf& gameValue = defaultGameValue);
engine::Session toSession(const model::Document& document, const Registry& registry,
                          const std::filesystem::path& folder);

// The engine change that plays part, as part.play and part.event ask for it.
engine::PartChange partChange(const model::Marker& part, core::PartSync sync, const model::Marker* via = nullptr);
// The engine change for a game event's move: its part, with the timing and via part of its trigger.
engine::PartChange partChange(const model::Document& document, const model::PartMove& move);

// Tells the engine where parts start and what each part's follow actions do.
void addParts(engine::Session& session, const model::Document& document);

// A plugin insert needs a live plugin, so toSession leaves it out and this puts it in the track's chain in its place,
// with the plugin the lookup finds, and adds the lanes of its params. An insert the lookup finds no plugin for stays
// out.
void attachPluginInserts(engine::Track& track, const model::Track& source, const PluginLookup& plugins);

// One track routed to a device that is gone or cannot run at sampleRate must not stop the others, so we clear its
// route for the engine and report it.
std::vector<engine::SessionError> dropUnusableDevices(engine::Session& session,
                                                      std::span<const engine::AudioDeviceInfo> devices,
                                                      std::span<const engine::MidiPortInfo> ports, double sampleRate);
// An armed or monitored track would capture silence while the system blocks audio input, so we clear its input
// route and report the fix.
std::vector<engine::SessionError> dropInputsWithoutMicrophone(engine::Session& session, MicrophoneAccess access);
// Older builds could store a device id with text after it; a known id that starts the stored one replaces it.
void repairDeviceIds(model::Document& document, std::span<const engine::AudioDeviceInfo> devices);

}  // namespace emerick::app
