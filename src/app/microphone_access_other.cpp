#include "emerick/app/microphone_access.hpp"

namespace emerick::app {

MicrophoneAccess microphoneAccess() { return MicrophoneAccess::allowed; }

void requestMicrophoneAccess(QObject* /*context*/, const std::function<void()>& /*done*/) {}

}  // namespace emerick::app
