// The null backend's thread is the audio thread: it calls the callback once per block period at realtime speed.

#include <chrono>
#include <thread>
#include <utility>
#include <vector>

#include "clock.hpp"
#include "emerick/engine/device_backends.hpp"

namespace emerick::engine {

NullAudioBackend::NullAudioBackend(std::vector<AudioDeviceInfo> devices) : devices_(std::move(devices)) {}

NullAudioBackend::~NullAudioBackend() { close(); }

std::vector<AudioDeviceInfo> NullAudioBackend::devices() { return devices_; }

StreamLayout NullAudioBackend::open(const StreamRequest& request, AudioCallback callback) {
    close();
    const StreamLayout layout = concatenateDevices(devices_, request);
    const auto frames = static_cast<std::size_t>(layout.maxFrames);
    std::vector<float> silence(frames, 0.0F);
    std::vector<std::vector<float>> outputBuffers(static_cast<std::size_t>(layout.outputChannels),
                                                  std::vector<float>(frames));
    std::vector<const float*> inputs(static_cast<std::size_t>(layout.inputChannels), silence.data());
    std::vector<float*> outputs;
    outputs.reserve(outputBuffers.size());
    for (std::vector<float>& buffer : outputBuffers) {
        outputs.push_back(buffer.data());
    }
    // NOLINTNEXTLINE(bugprone-exception-escape): the audio callback never throws, so a throw here should terminate.
    thread_ = std::jthread([layout, callback = std::move(callback), silence = std::move(silence),
                            outputBuffers = std::move(outputBuffers), inputs = std::move(inputs),
                            outputs = std::move(outputs)](const std::stop_token& stop) {
        const auto period = std::chrono::nanoseconds(framesToNs(layout.maxFrames, layout.sampleRate));
        auto deadline = std::chrono::steady_clock::now();
        while (!stop.stop_requested()) {
            callback({layout.maxFrames, steadyNowNs(), inputs, outputs});
            deadline += period;
            std::this_thread::sleep_until(deadline);
        }
    });
    return layout;
}

void NullAudioBackend::close() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

}  // namespace emerick::engine
