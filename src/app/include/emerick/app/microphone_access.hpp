#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace emerick::app {

// What the system lets the app record. Platforms that ask for no permission always allow it.
enum class MicrophoneAccess : std::uint8_t { allowed, undecided, denied };

MicrophoneAccess microphoneAccess();

// Asks the user once; done runs on the UI thread after the answer.
void requestMicrophoneAccess(const std::function<void()>& done);

// The fix to show for a track whose input the system silences, or nothing when it records.
std::optional<std::string> microphoneProblem(MicrophoneAccess access);

}  // namespace emerick::app
