#include <sndfile.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <numeric>

#include "emerick/engine/engine.hpp"
#include "emerick/engine/sound_file.hpp"
#include "rig.hpp"

using namespace emerick::engine;
using namespace emerick::engine::test;

namespace {

// At 120 BPM a beat of 960 ticks lasts 24000 frames, so a pass of the cycle from beat 2 to beat 3 is 24000 frames.
const emerick::core::TempoMap kTempo{120.0, {4, 4}};
constexpr Ticks kCycleStart = 960;
constexpr Ticks kCycleEnd = 1920;
constexpr Frames kPass = 24000;
using Bytes = std::vector<std::uint8_t>;

std::vector<float> readWav(const std::filesystem::path& path) {
    SF_INFO info{};
    SNDFILE* file = openSoundFile(path, SFM_READ, &info);
    REQUIRE(file != nullptr);
    std::vector<float> samples(static_cast<std::size_t>(info.frames * info.channels));
    sf_readf_float(file, samples.data(), info.frames);
    sf_close(file);
    return samples;
}

Track vocalTrack(double recordDelayMs = 0.0) {
    Track track{.id = "vox", .kind = TrackKind::audio, .armed = true, .recordDelayMs = recordDelayMs};
    track.audioIn = {"interface", {2}};
    return track;
}

Track keysTrack() {
    Track track{.id = "keys", .kind = TrackKind::midi, .armed = true};
    track.midiIn = {kPort1, 0};
    return track;
}

Session cycleSession(const Track& track, const std::filesystem::path& folder) {
    return {.tempo = kTempo,
            .tracks = {track},
            .takeFolder = folder,
            .cycle = {.start = kCycleStart, .end = kCycleEnd, .restart = {}}};
}

void startRecordingAtCycle(Rig& rig) {
    rig.engine.locate(kCycleStart);
    rig.audio.process(kBlock);
    rig.engine.setRecording(true);
    rig.engine.play();
}

std::vector<RecordedTake> stopAndCollect(Rig& rig, std::size_t count) {
    rig.engine.stop();
    rig.audio.process(kBlock);
    std::vector<RecordedTake> takes;
    REQUIRE(waitFor([&] {
        for (RecordedTake& take : rig.engine.takeRecordings()) {
            takes.push_back(std::move(take));
        }
        return takes.size() >= count;
    }));
    std::ranges::stable_sort(takes, {}, &RecordedTake::pass);
    return takes;
}

std::vector<float> ramp(Frames frames) {
    std::vector<float> samples(static_cast<std::size_t>(frames));
    std::iota(samples.begin(), samples.end(), 0.0F);
    return samples;
}

}  // namespace

TEST_CASE("recording over three cycle passes makes three takes of the cycle's length with no gap at the wraps") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(vocalTrack(), folder.path));
    rig.audio.setInput("interface", 2, ramp(kPass * 4));
    startRecordingAtCycle(rig);
    rig.audio.process(kPass * 3);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 3);

    REQUIRE(takes.size() == 3);
    float expected = readWav(takes[0].audioFile).front();
    for (std::uint32_t pass = 0; pass < takes.size(); ++pass) {
        INFO(pass);
        CHECK(takes[pass].cycled);
        CHECK(takes[pass].pass == pass);
        CHECK(takes[pass].startTick == kCycleStart);
        const std::vector<float> samples = readWav(takes[pass].audioFile);
        REQUIRE(samples.size() == static_cast<std::size_t>(kPass));
        for (const float sample : samples) {
            REQUIRE(sample == expected);
            expected += 1.0F;
        }
    }
}

TEST_CASE("a take cut at a wrap keeps the input latency each pass skips, so every pass lines up") {
    constexpr Frames kLatency = 100;
    Rig rig(kBlock, 0, kLatency);
    const TempFolder folder;
    rig.engine.setSession(cycleSession(vocalTrack(), folder.path));
    rig.audio.setInput("interface", 2, ramp(kPass * 4));
    startRecordingAtCycle(rig);
    rig.audio.process(kPass * 2 + kBlock * 10);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 3);

    REQUIRE(takes.size() == 3);
    const std::vector<float> first = readWav(takes[0].audioFile);
    REQUIRE(first.size() == static_cast<std::size_t>(kPass));
    float expected = first.front();
    CHECK(expected >= static_cast<float>(kLatency));
    std::vector<float> all = first;
    for (std::size_t pass = 1; pass < takes.size(); ++pass) {
        const std::vector<float> samples = readWav(takes[pass].audioFile);
        all.insert(all.end(), samples.begin(), samples.end());
    }
    CHECK(readWav(takes[1].audioFile).size() == static_cast<std::size_t>(kPass));
    for (const float sample : all) {
        REQUIRE(sample == expected);
        expected += 1.0F;
    }
}

TEST_CASE("a record delay that moves takes later hands the end of each pass to the next take") {
    constexpr Frames kDelay = 96;
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(vocalTrack(2.0), folder.path));
    rig.audio.setInput("interface", 2, ramp(kPass * 4));
    startRecordingAtCycle(rig);
    rig.audio.process(kPass * 2 + kBlock * 10);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 3);

    REQUIRE(takes.size() == 3);
    std::vector<float> all;
    for (std::size_t pass = 0; pass < takes.size(); ++pass) {
        const std::vector<float> samples = readWav(takes[pass].audioFile);
        if (pass < 2) {
            CHECK(samples.size() == static_cast<std::size_t>(kPass));
        }
        all.insert(all.end(), samples.begin(), samples.end());
    }
    CHECK(std::all_of(all.begin(), all.begin() + kDelay, [](float sample) { return sample == 0.0F; }));
    float expected = all[kDelay];
    for (std::size_t index = kDelay; index < all.size(); ++index) {
        REQUIRE(all[index] == expected);
        expected += 1.0F;
    }
}

TEST_CASE("a MIDI note held across a wrap ends at the cycle end and starts the next take from its start") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(keysTrack(), folder.path));
    startRecordingAtCycle(rig);
    const Frames start = rig.audio.processedFrames();
    const auto playAt = [&](Frames frame, const Bytes& bytes) {
        rig.audio.process(start + frame - rig.audio.processedFrames());
        rig.midi.inject(kPort1, bytes, rig.audio.hostTimeAt(rig.audio.processedFrames()));
    };
    playAt(12800, {0x90, 60, 100});
    playAt(kPass + 6400, {0x80, 60, 0});
    playAt(kPass + 12800, {0x90, 62, 90});
    playAt(kPass * 2 + 6400, {0x80, 62, 0});
    rig.audio.process(kBlock);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 3);

    REQUIRE(takes.size() == 3);
    const auto event = [](Ticks tick, Bytes bytes) { return MidiEvent{tick, std::move(bytes)}; };
    CHECK(takes[0].startTick == kCycleStart);
    CHECK(takes[0].endTick == kCycleEnd);
    CHECK(takes[0].midiEvents == std::vector{event(512, {0x90, 60, 100}), event(960, {0x80, 60, 0})});
    CHECK(takes[1].startTick == kCycleStart);
    CHECK(takes[1].endTick == kCycleEnd);
    CHECK(takes[1].midiEvents == std::vector{event(0, {0x90, 60, 100}), event(256, {0x80, 60, 0}),
                                             event(512, {0x90, 62, 90}), event(960, {0x80, 62, 0})});
    CHECK(takes[2].startTick == kCycleStart);
    CHECK(takes[2].endTick == 0);
    CHECK(takes[2].midiEvents == std::vector{event(0, {0x90, 62, 90}), event(256, {0x80, 62, 0})});
}

TEST_CASE("recording without the cycle on makes one plain take") {
    Rig rig;
    const TempFolder folder;
    Session session = cycleSession(vocalTrack(), folder.path);
    session.cycle = {};
    rig.engine.setSession(session);
    rig.audio.setInput("interface", 2, ramp(kPass * 3));
    rig.engine.setRecording(true);
    rig.engine.play();
    rig.audio.process(kPass * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 1);

    REQUIRE(takes.size() == 1);
    CHECK_FALSE(takes[0].cycled);
    CHECK(readWav(takes[0].audioFile).size() == static_cast<std::size_t>(kPass * 2));
}

TEST_CASE("a cycle changed while recording leaves the recording on the cycle it started with") {
    Rig rig;
    const TempFolder folder;
    Session session = cycleSession(vocalTrack(), folder.path);
    rig.engine.setSession(session);
    rig.audio.setInput("interface", 2, ramp(kPass * 4));
    startRecordingAtCycle(rig);
    rig.audio.process(kPass / 2);

    session.cycle = {.start = kCycleStart, .end = kCycleStart + 480, .restart = {}};
    rig.engine.setSession(session);
    rig.audio.process(kPass * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 2);

    REQUIRE(takes.size() >= 2);
    CHECK(takes[0].startTick == kCycleStart);
    CHECK(takes[0].endTick == kCycleEnd);
    CHECK(readWav(takes[0].audioFile).size() == static_cast<std::size_t>(kPass));
    CHECK(readWav(takes[1].audioFile).size() == static_cast<std::size_t>(kPass));
}

namespace {

void injectAt(Rig& rig, Frames start, Frames frame, const Bytes& bytes) {
    rig.audio.process(start + frame - rig.audio.processedFrames());
    rig.midi.inject(kPort1, bytes, rig.audio.hostTimeAt(rig.audio.processedFrames()));
}

MidiEvent event(Ticks tick, Bytes bytes) { return {tick, std::move(bytes)}; }

}  // namespace

TEST_CASE("a note-off exactly at a wrap ends the pass the wrap ends and leaves no ghost note in the next take") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(keysTrack(), folder.path));
    startRecordingAtCycle(rig);
    const Frames start = rig.audio.processedFrames();
    injectAt(rig, start, 1000, {0x90, 60, 100});
    injectAt(rig, start, kPass, {0x80, 60, 0});
    rig.audio.process(kBlock * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 1);

    REQUIRE(takes.size() == 1);
    CHECK(takes[0].midiEvents == std::vector{event(40, {0x90, 60, 100}), event(960, {0x80, 60, 0})});
}

TEST_CASE("an event from just before a wrap that the next block delivers stays in the pass it happened in") {
    Rig rig;
    const TempFolder folder;
    Session session = cycleSession(keysTrack(), folder.path);
    session.cycle.end = 1930;
    rig.engine.setSession(session);
    startRecordingAtCycle(rig);
    const Frames start = rig.audio.processedFrames();
    constexpr Frames kLongPass = 24250;
    injectAt(rig, start, 1000, {0x90, 60, 100});
    while (rig.audio.processedFrames() <= start + kLongPass) {
        rig.audio.process(kBlock);
    }
    rig.midi.inject(kPort1, Bytes{0x80, 60, 0}, rig.audio.hostTimeAt(start + kLongPass - 3));
    rig.audio.process(kBlock * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 1);

    REQUIRE(takes.size() == 1);
    REQUIRE(takes[0].midiEvents.size() == 2);
    CHECK(takes[0].midiEvents[1].bytes == Bytes{0x80, 60, 0});
    CHECK(takes[0].midiEvents[1].tick >= 968);
}

TEST_CASE("a take that starts past the cycle end keeps its events where they were played") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(keysTrack(), folder.path));
    rig.engine.locate(kCycleEnd + 480);
    rig.audio.process(kBlock);
    rig.engine.setRecording(true);
    rig.engine.play();
    rig.audio.process(kBlock);
    const Frames start = rig.audio.processedFrames();
    injectAt(rig, start, 1000, {0x90, 60, 100});
    injectAt(rig, start, 5000, {0x80, 60, 0});
    rig.audio.process(kBlock * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 1);

    REQUIRE(takes.size() == 1);
    CHECK_FALSE(takes[0].cycled);
    REQUIRE(takes[0].midiEvents.size() == 2);
    CHECK(takes[0].midiEvents[1].tick - takes[0].midiEvents[0].tick == 160);
    CHECK(takes[0].midiEvents[0].tick >= 40);
}

TEST_CASE("turning the cycle on while a take records leaves the take running straight on") {
    Rig rig;
    const TempFolder folder;
    Session session = cycleSession(vocalTrack(), folder.path);
    session.cycle = {};
    rig.engine.setSession(session);
    rig.audio.setInput("interface", 2, ramp(kPass * 4));
    rig.engine.setRecording(true);
    rig.engine.play();
    rig.audio.process(kPass / 2);
    rig.engine.setSession(cycleSession(vocalTrack(), folder.path));
    rig.audio.process(kPass * 2);

    CHECK(rig.engine.position().frames == kPass / 2 + kPass * 2);
    const std::vector<RecordedTake> takes = stopAndCollect(rig, 1);
    REQUIRE(takes.size() == 1);
    CHECK_FALSE(takes[0].cycled);
}

TEST_CASE("a held sustain pedal and pitch bend stop at the cycle end and start again in the next take") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(keysTrack(), folder.path));
    startRecordingAtCycle(rig);
    const Frames start = rig.audio.processedFrames();
    injectAt(rig, start, 1000, {0xB0, 64, 127});
    injectAt(rig, start, 2000, {0xE0, 0, 96});
    injectAt(rig, start, kPass + 1500, {0x90, 60, 100});
    rig.audio.process(kBlock * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 2);

    REQUIRE(takes.size() == 2);
    CHECK(takes[0].midiEvents.back() == event(960, {0xE0, 0, 64}));
    CHECK(takes[0].midiEvents[takes[0].midiEvents.size() - 2] == event(960, {0xB0, 64, 0}));
    CHECK(takes[1].midiEvents ==
          std::vector{event(0, {0xB0, 64, 127}), event(0, {0xE0, 0, 96}), event(60, {0x90, 60, 100})});
}

TEST_CASE("a note held with the sustain pedal through a pass that plays nothing keeps its pedal in that take") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(keysTrack(), folder.path));
    startRecordingAtCycle(rig);
    const Frames start = rig.audio.processedFrames();
    injectAt(rig, start, 1000, {0xB0, 64, 127});
    injectAt(rig, start, 2000, {0x90, 60, 100});
    injectAt(rig, start, (kPass * 2) + 6400, {0x80, 60, 0});
    rig.audio.process(kBlock * 2);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 3);

    REQUIRE(takes.size() == 3);
    CHECK(takes[1].midiEvents == std::vector{event(0, {0xB0, 64, 127}), event(0, {0x90, 60, 100}),
                                             event(960, {0x80, 60, 0}), event(960, {0xB0, 64, 0})});
    CHECK(takes[2].midiEvents.front() == event(0, {0xB0, 64, 127}));
}

TEST_CASE("a wrap before the latency frames are used up still cuts the pass at its length") {
    constexpr Frames kShortPass = 12000;
    Rig rig(kBlock, 0, 15000);
    const TempFolder folder;
    Session session = cycleSession(vocalTrack(), folder.path);
    session.cycle.end = kCycleStart + 480;
    rig.engine.setSession(session);
    rig.audio.setInput("interface", 2, ramp(kPass * 4));
    startRecordingAtCycle(rig);
    rig.audio.process(kShortPass * 5);

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 4);

    REQUIRE(takes.size() >= 4);
    for (std::size_t pass = 0; pass < 2; ++pass) {
        CHECK(readWav(takes[pass].audioFile).size() == static_cast<std::size_t>(kShortPass));
    }
    const std::vector<float> second = readWav(takes[1].audioFile);
    CHECK(second.front() == readWav(takes[0].audioFile).back() + 1.0F);
}

TEST_CASE("a controller left parked at a wrap makes no take of its own in a pass that plays nothing") {
    Rig rig;
    const TempFolder folder;
    rig.engine.setSession(cycleSession(keysTrack(), folder.path));
    startRecordingAtCycle(rig);
    const Frames start = rig.audio.processedFrames();
    injectAt(rig, start, 1000, {0x90, 60, 100});
    injectAt(rig, start, 2000, {0x80, 60, 0});
    injectAt(rig, start, 3000, {0xB0, 1, 50});
    rig.audio.process(kPass + 2000 - (rig.audio.processedFrames() - start));

    const std::vector<RecordedTake> takes = stopAndCollect(rig, 1);

    REQUIRE(takes.size() == 1);
    CHECK(takes[0].pass == 0);
    CHECK(takes[0].midiEvents.back() == event(960, {0xB0, 1, 0}));
}
