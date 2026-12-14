#include "emerick/app/microphone_access.hpp"

namespace emerick::app {

std::optional<std::string> microphoneProblem(MicrophoneAccess access) {
    switch (access) {
        case MicrophoneAccess::allowed:
            return std::nullopt;
        case MicrophoneAccess::undecided:
            return "Allow Emerick in the system dialog to record";
        case MicrophoneAccess::denied:
            break;
    }
    return "Allow Emerick under System Settings > Privacy & Security > Microphone to record";
}

}  // namespace emerick::app
