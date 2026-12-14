#pragma once

#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "emerick/engine/audio_backend.hpp"
#include "emerick/engine/midi_backend.hpp"

namespace emerick::engine {

// Calls the callback at realtime speed from its own thread with silent fake devices, for headless runs.
class NullAudioBackend final : public AudioBackend {
public:
    explicit NullAudioBackend(std::vector<AudioDeviceInfo> devices = {{"null", "Null Device", 2, 2}});
    ~NullAudioBackend() override;
    NullAudioBackend(const NullAudioBackend&) = delete;
    NullAudioBackend& operator=(const NullAudioBackend&) = delete;
    NullAudioBackend(NullAudioBackend&&) = delete;
    NullAudioBackend& operator=(NullAudioBackend&&) = delete;

    [[nodiscard]] std::vector<AudioDeviceInfo> devices() override;
    StreamLayout open(const StreamRequest& request, AudioCallback callback) override;
    void close() override;

private:
    std::vector<AudioDeviceInfo> devices_;
    std::jthread thread_;
};

#ifdef __APPLE__
// Real devices through the CoreAudio HAL. Several devices open as one private aggregate device with drift
// compensation. A requested device runs at the requested rate or open throws, and at the nearest buffer size it
// allows; the default output device keeps the rate and buffer size it runs at.
class CoreAudioBackend final : public AudioBackend {
public:
    CoreAudioBackend();
    ~CoreAudioBackend() override;
    CoreAudioBackend(const CoreAudioBackend&) = delete;
    CoreAudioBackend& operator=(const CoreAudioBackend&) = delete;
    CoreAudioBackend(CoreAudioBackend&&) = delete;
    CoreAudioBackend& operator=(CoreAudioBackend&&) = delete;

    [[nodiscard]] std::vector<AudioDeviceInfo> devices() override;
    StreamLayout open(const StreamRequest& request, AudioCallback callback) override;
    void close() override;
    [[nodiscard]] bool capturesFromHardware() const override { return true; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#else
// Real devices through miniaudio; a stream opens one device.
class MiniaudioBackend final : public AudioBackend {
public:
    MiniaudioBackend();
    ~MiniaudioBackend() override;
    MiniaudioBackend(const MiniaudioBackend&) = delete;
    MiniaudioBackend& operator=(const MiniaudioBackend&) = delete;
    MiniaudioBackend(MiniaudioBackend&&) = delete;
    MiniaudioBackend& operator=(MiniaudioBackend&&) = delete;

    [[nodiscard]] std::vector<AudioDeviceInfo> devices() override;
    StreamLayout open(const StreamRequest& request, AudioCallback callback) override;
    void close() override;
    [[nodiscard]] bool capturesFromHardware() const override { return true; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#endif

class LibremidiBackend final : public MidiBackend {
public:
    LibremidiBackend();
    ~LibremidiBackend() override;
    LibremidiBackend(const LibremidiBackend&) = delete;
    LibremidiBackend& operator=(const LibremidiBackend&) = delete;
    LibremidiBackend(LibremidiBackend&&) = delete;
    LibremidiBackend& operator=(LibremidiBackend&&) = delete;

    [[nodiscard]] std::vector<MidiPortInfo> ports() override;
    std::unique_ptr<MidiInput> openInput(const std::string& portId, MidiReceive receive) override;
    std::unique_ptr<MidiOutput> openOutput(const std::string& portId) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace emerick::engine
