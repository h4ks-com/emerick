#include "emerick/app/microphone_access.hpp"

namespace emerick::app {

std::optional<std::string> microphoneProblem(MicrophoneAccess access) {
    switch (access) {
        case MicrophoneAccess::allowed:
            return std::nullopt;
        case MicrophoneAccess::undecided:
            return "waiting for the microphone permission, allow Emerick in the system dialog";
        case MicrophoneAccess::denied:
            break;
    }
    return "the system blocks audio input for Emerick, so allow Emerick under System Settings > Privacy & Security > "
           "Microphone";
}

}  // namespace emerick::app
