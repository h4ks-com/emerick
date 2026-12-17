#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "emerick/app/instruments.hpp"
#include "emerick/app/nav.hpp"
#include "emerick/app/onset_cache.hpp"
#include "emerick/app/peak_cache.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/track_meters.hpp"
#include "emerick/app/warp_renders.hpp"
#include "emerick/engine/engine.hpp"
#include "emerick/model/project.hpp"

namespace emerick::app {

inline constexpr int kMidiChannels = 16;
inline constexpr int kTrackColors = 8;
inline constexpr std::string_view kAutosaveSetting = "project.autosave";

// A take in progress as the tracks area draws it, until it lands as a clip and one undo step.
struct TakePreview {
    std::uint64_t take = 0;
    core::Ticks start = 0;
    core::Ticks length = 0;
    std::filesystem::path audioFile;
    core::Frames frames = 0;
    bool heardMidi = false;
    // The take's events from the chunk the playhead is in, which starts at live.startTick.
    engine::RecordedTake live;
    // The track as the chunks before live.startTick leave it, with a clip per chunk on a MIDI track. These chunks never
    // change again, so an update only redoes the live one.
    std::optional<model::Track> frozen;
    // The frozen track with the live chunk added, for every kind but audio, once the take holds any MIDI.
    std::optional<model::Track> track;
};

// How a device follows playback, as a plugin reports it. The transport shows the short label, such as "Main B 3/4",
// or a warning icon when it is not ok, with the label and the multiline detail in a tooltip.
struct SyncStatus {
    std::string label;
    std::string detail;
    bool ok = true;
};

class ProjectController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString positionText READ positionText NOTIFY transportChanged)
    Q_PROPERTY(qint64 positionTicks READ positionTicks NOTIFY transportChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY transportChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY transportChanged)
    Q_PROPERTY(QString streamError READ streamError NOTIFY transportChanged)
    Q_PROPERTY(QString startReason READ startReason NOTIFY transportChanged)
    Q_PROPERTY(QVariantList syncBadges READ syncBadges NOTIFY syncChanged)
    Q_PROPERTY(QString tempoText READ tempoText NOTIFY projectChanged)
    Q_PROPERTY(qint64 ticksPerBeat READ ticksPerBeat NOTIFY projectChanged)
    Q_PROPERTY(qint64 ticksPerBar READ ticksPerBar NOTIFY projectChanged)
    Q_PROPERTY(qint64 ticksPerQuarter READ ticksPerQuarter CONSTANT)
    Q_PROPERTY(qint64 endTicks READ endTicks NOTIFY projectChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY projectChanged)
    Q_PROPERTY(QVariantMap parts READ parts NOTIFY partsChanged)
    Q_PROPERTY(QVariantList gameParams READ gameParams NOTIFY gameParamsChanged)
    Q_PROPERTY(QVariantMap cycle READ cycle NOTIFY projectChanged)
    Q_PROPERTY(double masterGainDb READ masterGainDb NOTIFY projectChanged)
    Q_PROPERTY(QVariantList masterInserts READ masterInserts NOTIFY projectChanged)
    Q_PROPERTY(QVariantMap instruments READ instrumentsInfo NOTIFY projectChanged)
    Q_PROPERTY(QVariantMap routeDevices READ routeDevices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList midiSources READ midiSources NOTIFY projectChanged)
    Q_PROPERTY(QVariantMap trackErrors READ trackErrors NOTIFY trackErrorsChanged)
    Q_PROPERTY(QVariantList healthIssues READ healthIssues NOTIFY healthChanged)
    Q_PROPERTY(int midiChannelCount READ midiChannelCount CONSTANT)
    Q_PROPERTY(int trackColorCount READ trackColorCount CONSTANT)
    Q_PROPERTY(QString name READ name NOTIFY fileChanged)
    Q_PROPERTY(bool edited READ edited NOTIFY fileChanged)
    // Counts finished onset analyses, so a binding that reads it asks clipOnsets again once one lands.
    Q_PROPERTY(int onsetsRevision READ onsetsRevision NOTIFY onsetsAnalyzed)

public:
    // New projects go to projectsFolder, by default Emerick in the platform's music folder. When the app quits we
    // leave the project the way newProject does.
    ProjectController(const Registry& registry, std::unique_ptr<engine::AudioBackend> audio,
                      std::unique_ptr<engine::MidiBackend> midi, engine::Engine::Options options = {},
                      const std::filesystem::path& projectsFolder = {}, QObject* parent = nullptr);

    [[nodiscard]] model::Project& project() { return project_; }
    [[nodiscard]] const model::Project& project() const { return project_; }
    [[nodiscard]] const Registry& registry() const { return registry_; }
    [[nodiscard]] engine::Engine& engine() { return engine_; }
    [[nodiscard]] WarpRenders& warpRenders() { return warpRenders_; }
    [[nodiscard]] OnsetCache& onsets() { return onsets_; }
    // Each track as the engine plays it since the last publish.
    [[nodiscard]] const EngineTrackCache& engineTracks() const { return engineTracks_; }
    [[nodiscard]] const engine::Engine& engine() const { return engine_; }
    // The project bundle, a folder named "<name>.erk" holding project.json and audio/.
    [[nodiscard]] const std::filesystem::path& folder() const { return folder_; }
    [[nodiscard]] const std::filesystem::path& projectsFolder() const { return projectsFolder_; }
    // An untitled project keeps the name we gave it until saveAs names it.
    [[nodiscard]] bool untitled() const { return untitled_; }
    // Counts the changes to the document, so a reader can tell when to read it again.
    [[nodiscard]] std::uint64_t revision() const { return revision_; }
    [[nodiscard]] QString name() const;
    // Edited means project.json lags the document; autosave writes it about 2 s after the last edit.
    [[nodiscard]] bool edited() const { return edited_; }
    [[nodiscard]] int onsetsRevision() const { return onsetsRevision_; }
    [[nodiscard]] double sampleRate() const { return options_.sampleRate; }
    [[nodiscard]] const std::string& sessionError() const { return sessionError_; }
    // A damaged take still becomes a clip when the engine kept any of it. Its error stays listed while an audible clip
    // of that file sits on the track, so deleting or muting the clip clears it.
    [[nodiscard]] std::vector<engine::SessionError> takeErrors() const;
    // Tracks whose audio device is gone; they play without that route.
    [[nodiscard]] const std::vector<engine::SessionError>& routeErrors() const { return routeErrors_; }

    // Each of these first stops the transport and keeps every pending take in the current project. Leaving a
    // project saves it while autosave is on and the file is ours, and an untitled project with nothing in it is
    // deleted.
    void newProject();
    // Takes the bundle or the project.json inside it. Opening the open project reloads it when its file changed on
    // disk since we last read or wrote it.
    void open(const std::filesystem::path& path);
    void save();
    // Adds the .erk suffix when it is missing. An untitled bundle moves to the new path, any other is copied.
    void saveAs(const std::filesystem::path& path);
    // Deletes the files in audio/ that no clip uses and returns their names.
    std::vector<std::string> removeUnusedAudio();

    // Each waits briefly until the engine reports the commanded state.
    void play();
    void stop();
    void record();
    // We return the position it moves to, since a busy engine can report the move only after the wait.
    core::Ticks locate(core::Ticks ticks);
    // While playing, the change waits in the engine for its sync; while stopped, playback starts at the part.
    void playPart(const model::Marker& part, const engine::PartChange& change);
    // The part the engine's waiting change leads to, whether a part.play, a trigger, a via part or a follow action
    // queued it.
    [[nodiscard]] std::optional<model::MarkerId> queuedPart() const;
    // Sends every track type's panic messages, then the engine's panic. It works while stopped.
    void panic();
    // A plugin reports under its own source name; the transport shows each status, and an empty label removes it.
    void setSyncStatus(const std::string& source, SyncStatus status);
    [[nodiscard]] const std::map<std::string, SyncStatus>& syncStatus() const { return syncStatus_; }
    // Why play started where it did, from a track type's alignStart, until the transport stops. Otherwise why the
    // cycle starts before its left locator, while it is on.
    [[nodiscard]] QString startReason() const { return startReason_.isEmpty() ? cycleReason_ : startReason_; }
    [[nodiscard]] QVariantList syncBadges() const;

    // Live toggles reach the engine at the next block, before the rebuilt session does.
    void setLiveMute(const model::TrackId& id, bool value);
    void setLiveSolo(const model::TrackId& id, bool value);
    void setLiveArmed(const model::TrackId& id, bool value);
    void setLiveGain(const model::TrackId& id, double db);
    void setLivePan(const model::TrackId& id, double pan);

    // While the transport runs and the track is in Touch or Latch, a control move writes value into the param's lane
    // and returns true, and the caller leaves the track's own setting alone. The engine plays the written value until
    // the pass ends: in Touch when the gesture ends, in Latch when the transport stops. Each pass is one undo step.
    bool writeAutomation(const model::TrackId& id, const std::string& param, double value);
    // The value the param plays now: the value being written, or the lane's value at the playhead.
    [[nodiscard]] std::optional<double> automatedValue(const model::Track& track, std::string_view param) const;

    // The metronome plays from these settings once the next flush publishes them.
    void setMetronome(const engine::Metronome& metronome);
    // A monitor taps the signal it shows under its own name, from the session this publishes; a null tap removes it.
    void setTap(const std::string& owner, std::shared_ptr<engine::SignalTap> tap);
    // Playback and exports read the pan law from the registry; a new law reaches playback at the next flush.
    void panLawChanged(engine::PanLaw law);
    // MIDI chase and clock while stopped reach the engine at the next flush.
    void midiSyncChanged(bool chase, bool clockWhileStopped);

    // Returns how many finished takes it added, one undo step each.
    int collectTakes();
    // The track's take in progress, or null while it records none.
    [[nodiscard]] const TakePreview* takePreview(const model::TrackId& id) const;

    // Project edits reach the engine and the views once per event loop turn; flush sends a pending one right away.
    void flush();
    // Converts the track for the engine again at the next flush, for a track type whose engine track changes with no
    // edit, such as a vocal track once a phrase renders.
    void reconvert(const model::TrackId& id);
    // Tests turn this off, since whether the app is active depends on the host and not on the test.
    void setWarmWhileActive(bool enabled) { warmWhileActive_ = enabled; }
    // Replaces the system's microphone permission with another reading, for tests.
    void setMicrophoneAccessReader(std::function<MicrophoneAccess()> reader) {
        readMicrophoneAccess_ = std::move(reader);
    }
    // Lists the devices again; we also do this whenever a backend reports a device change.
    void refreshDevices();
    // Each save writes the view that save returns into the project, and opening a project hands its view to restore.
    void setViewStore(std::function<nlohmann::json()> save, std::function<void(const nlohmann::json&)> restore) {
        saveView_ = std::move(save);
        restoreView_ = std::move(restore);
    }

    [[nodiscard]] QString positionText() const;
    [[nodiscard]] qint64 positionTicks() const { return displayPosition_.value_or(engine_.position().ticks); }
    // While set, the playhead and the counter show ticks and the transport stays where it is, as a video render needs.
    void setDisplayPosition(std::optional<core::Ticks> ticks);
    [[nodiscard]] bool playing() const { return engine_.playing(); }
    [[nodiscard]] bool recording() const { return recording_; }
    [[nodiscard]] bool recordsCycleTakes() const { return recording_ && recordingCycle_; }
    // Set while the audio device stopped calling back, until it runs again.
    [[nodiscard]] QString streamError() const;
    [[nodiscard]] QString tempoText() const;
    [[nodiscard]] qint64 ticksPerBeat() const { return project_.document().tempo.ticksPerBeat(); }
    [[nodiscard]] qint64 ticksPerBar() const { return project_.document().tempo.ticksPerBar(); }
    [[nodiscard]] static qint64 ticksPerQuarter() { return core::kTicksPerQuarter; }
    [[nodiscard]] qint64 endTicks() const;
    // The nearest beat when the edit.snap setting is on, else ticks unchanged; never before bar 1.
    [[nodiscard]] qint64 snapped(qint64 ticks) const;
    // Where a drag or click puts ticks: snapped as edit.snap says, or the other way while Ctrl (Command on macOS) is
    // held, as Logic does with Control.
    Q_INVOKABLE qint64 placed(qint64 ticks, int modifiers) const;
    // The same on a grid of step ticks, such as the piano roll's.
    Q_INVOKABLE qint64 placedOn(qint64 ticks, int modifiers, qint64 step) const;
    // Each marker's state in position order.
    [[nodiscard]] QVariantList markers() const;
    [[nodiscard]] QVariantMap parts() const;
    // Each game parameter with its range and its live value, in the order the project holds them.
    [[nodiscard]] QVariantList gameParams() const;
    // The live value of a game parameter: the one set last, kept within its range, else its default.
    [[nodiscard]] double gameValue(const model::GameParam& param) const;
    // Sets the live value, which the param lanes over it follow with a short ease, and which later sessions keep.
    void setGameValue(const model::GameParam& param, double value);
    // Each live instrument as Instruments::describe lists it, by track id.
    [[nodiscard]] QVariantMap instrumentsInfo() const;
    // The cycle's enabled flag and locators in ticks.
    [[nodiscard]] QVariantMap cycle() const;
    [[nodiscard]] double masterGainDb() const { return project_.document().masterGainDb; }
    [[nodiscard]] QVariantList masterInserts() const;
    [[nodiscard]] QVariantMap routeDevices() const { return routeDevices_; }
    // The tracks whose instrument sends MIDI, as entries of the MIDI input picker named "track / instrument".
    [[nodiscard]] QVariantList midiSources() const;
    // A position as bar.beat.tick, or with duration a length counted from zero, as the number fields show them.
    Q_INVOKABLE QString ticksText(qint64 ticks, bool duration) const;
    // Reads text in the same form, or plain ticks; returns -1 for text it cannot read.
    Q_INVOKABLE qint64 parseTicks(const QString& text, bool duration) const;
    // Points (progress, gain) along a fade in of the shape and curve, from 0 to 1, for a clip to draw.
    Q_INVOKABLE static QVariantList fadeCurve(const QString& shape, double curve);
    Q_INVOKABLE static double curveThroughMidpoint(const QString& shape, double gain);
    // The onsets of the audio clip's file where they play through markers, each {id, srcSec, tick}; none when the
    // file cannot be read, or while its analysis runs on another thread.
    Q_INVOKABLE QVariantList clipOnsets(const QString& clip, const QVariantList& markers);
    Q_INVOKABLE double msBetween(qint64 from, qint64 to) const;
    // Each instrument track's live CLAP instrument; a save writes their current states into the project.
    [[nodiscard]] Instruments& instruments() { return instruments_; }
    [[nodiscard]] const Instruments& instruments() const { return instruments_; }
    [[nodiscard]] TrackMeters& meters() { return meters_; }
    [[nodiscard]] const TrackMeters& meters() const { return meters_; }
    // Per track id, the reasons its routes do not play, one per line.
    [[nodiscard]] QVariantMap trackErrors() const { return trackErrors_; }
    Json checkHealth();
    [[nodiscard]] QVariantList healthIssues() const { return healthIssues_; }
    [[nodiscard]] static int midiChannelCount() { return kMidiChannels; }
    [[nodiscard]] static int trackColorCount() { return kTrackColors; }

signals:
    // Play and record emit this just before the engine starts, so a listener can still send MIDI ahead of Start.
    void aboutToPlay();
    void transportChanged();
    void syncChanged();
    void projectChanged();
    // The playing or queued part, or the parts themselves, may have changed.
    void partsChanged();
    // A game parameter or its live value changed.
    void gameParamsChanged();
    void onsetsAnalyzed();
    void projectReplaced();
    void devicesChanged();
    void trackErrorsChanged();
    void healthChanged();
    // The folder, the name or the edited flag changed.
    void fileChanged();
    // The track's take in progress grew, started or ended; trackDataChanged says whether its track data changed too.
    void takePreviewChanged(const QString& trackId, bool trackDataChanged);
    // A take in progress wrote audio with these finest peaks, emitted before the preview that shows them.
    void takePeaks(const std::filesystem::path& file, const emerick::app::Peaks& peaks);
    // An audio take landed, so its peaks now come from the finished file.
    void audioTakeLanded(const std::filesystem::path& file);

private:
    struct AutomationPass {
        model::TrackId track;
        std::string param;
        core::Ticks start = 0;
        std::vector<model::AutomationPoint> points;
        double lastValue = 0.0;
    };

    void releaseAutomation();
    // Writes the passes into their lanes as one undo step and ends them.
    void commitPasses(std::vector<AutomationPass> passes, core::Ticks end);
    void applyPasses(engine::Session& session) const;
    void createUntitled();
    void leave();
    void discardIfEmpty();
    void write();
    void autosave();
    [[nodiscard]] bool autosaves() const;
    [[nodiscard]] bool changedOnDisk() const;
    void rememberDiskTime();
    void listRouteDevices();
    void setEdited(bool value);
    void scheduleFlush();
    void guardMicrophone(engine::Session& session);
    void settleTakes();
    void awaitTakes();
    void activateNewestTakes();
    void waitForEngine(const std::function<bool()>& reached);
    void startEngine();
    [[nodiscard]] std::vector<const model::Track*> playingTracks() const;
    void sendTrackMidi(const model::Track& track, const std::vector<MidiMessage>& messages);
    void chaseTrackTypes(core::Ticks at);
    [[nodiscard]] std::optional<StartAlignment> earliestAlignment(core::Ticks at) const;
    core::Ticks alignStart();
    // The cycle the engine plays: its start moved where an audible track aligns it, and the track types' chase at that
    // start as its restart messages.
    engine::Cycle engineCycle();
    void publish();
    void updateTrackErrors();
    void applyPluginEdits();
    void keepWarmWhileActive();
    void logStreamChanges();
    void watchStream();
    void poll();
    void readLevels();
    void addTake(const engine::RecordedTake& take);
    void joinTakeGroup(model::Track& track, const engine::RecordedTake& take, model::TakeGroupId overlapped);
    void updatePreviews();
    void updatePreview(const std::string& trackId, engine::TakeProgress progress);
    void endPreview(const std::string& trackId);
    void moveTo(const std::filesystem::path& folder, model::Document document);
    [[nodiscard]] static qint64 snappedIf(bool snap, qint64 ticks, qint64 step);

    const Registry& registry_;
    engine::Engine::Options options_;
    engine::Engine engine_;
    model::Project project_;
    Instruments instruments_;
    std::filesystem::path projectsFolder_;
    std::filesystem::path folder_;
    bool untitled_ = false;
    bool edited_ = false;
    std::function<nlohmann::json()> saveView_;
    std::function<void(const nlohmann::json&)> restoreView_;
    std::filesystem::file_time_type writtenAt_;
    QTimer autosaveTimer_;
    EngineTrackCache engineTracks_;
    OnsetCache onsets_;
    WarpRenders warpRenders_;
    std::set<std::string> sessionTracks_;
    std::set<std::string> sessionAudioTracks_;
    std::set<std::string> pendingAudioTakes_;
    // The take group each track's cycle recording fills, and whether the recording in progress cycles.
    std::map<std::string, model::TakeGroupId> recordingGroups_;
    bool recordingCycle_ = false;
    std::string sessionError_;
    struct TakeError {
        engine::SessionError error;
        std::string clipFile;  // the take's file name, empty for an error with no clip
    };
    std::vector<TakeError> takeErrors_;
    std::vector<engine::SessionError> routeErrors_;
    std::vector<engine::SessionError> registeredWarnings_;
    engine::Metronome metronome_;
    std::map<std::string, std::shared_ptr<engine::SignalTap>, std::less<>> taps_;
    engine::PanLaw panLaw_ = engine::PanLaw::compensated;
    bool chaseMidi_ = true;
    bool clockWhileStopped_ = false;
    std::map<std::string, SyncStatus> syncStatus_;
    QString startReason_;
    QString cycleReason_;
    std::map<std::string, double> gameValues_;
    bool recording_ = false;
    bool flushPending_ = false;
    std::function<MicrophoneAccess()> readMicrophoneAccess_ = microphoneAccess;
    bool microphoneAsked_ = false;
    bool microphoneBlockedShown_ = false;
    std::uint64_t revision_ = 0;
    int onsetsRevision_ = 0;
    core::Ticks stopTicks_ = 0;
    core::Ticks lastTicks_ = -1;
    bool lastPlaying_ = false;
    TrackMeters meters_;
    std::chrono::steady_clock::time_point lastLevels_ = std::chrono::steady_clock::now();
    bool lastStalled_ = false;
    std::optional<core::Ticks> displayPosition_;
    QVariantMap trackErrors_;
    // QML reads the device lists on every project change, so we build them only when the devices change.
    QVariantMap routeDevices_;
    QVariantList healthIssues_;
    std::optional<std::chrono::steady_clock::time_point> lastActive_;
    bool warm_ = false;
    bool warmWhileActive_ = true;
    QString streamSummary_;
    std::vector<AutomationPass> passes_;
    std::map<std::string, TakePreview> previews_;
    QTimer timer_;
};

// Saves nav's timeline view with each save and restores it when a project opens, so every way of running the app opens
// a project as it was saved.
void keepViewWithProject(ProjectController& controller, Nav& nav);

}  // namespace emerick::app
