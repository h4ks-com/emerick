#include "emerick/app/wheel.hpp"

#include <algorithm>
#include <cmath>

namespace emerick::app {

QPointF Wheel::scroll(QPointF pixelDelta, QPointF angleDelta, bool shift, bool mouseWheel) {
    const auto axis = [](double pixels, double angle) { return pixels != 0 ? pixels : angle * kWheelPixelsPerAngle; };
    const QPointF delta{axis(pixelDelta.x(), angleDelta.x()), axis(pixelDelta.y(), angleDelta.y())};
    if (shift) {
        return {delta.x() != 0 ? delta.x() : delta.y(), 0};
    }
    if (mouseWheel && kWheelFlipsSideways) {
        return {-delta.x(), delta.y()};
    }
    return delta;
}

double Wheel::zoom(double angleDelta, bool inverted) {
    return std::exp((inverted ? -angleDelta : angleDelta) * kWheelZoomPerAngle);
}

int Wheel::sizeSteps(double pixels) { return static_cast<int>(std::lround(pixels * kWheelStepsPerPixel)); }

double Wheel::scrolled(double position, double delta, double content, double visible) {
    return std::clamp(position - delta, 0.0, std::max(0.0, content - visible));
}

}  // namespace emerick::app
