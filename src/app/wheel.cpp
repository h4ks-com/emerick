#include "emerick/app/wheel.hpp"

#include <cmath>

namespace emerick::app {

QPointF wheelScroll(QPointF pixelDelta, QPointF angleDelta, bool shift) {
    const auto axis = [](double pixels, double angle) { return pixels != 0 ? pixels : angle * kWheelPixelsPerAngle; };
    const QPointF delta{axis(pixelDelta.x(), angleDelta.x()), axis(pixelDelta.y(), angleDelta.y())};
    if (shift) {
        return {delta.x() != 0 ? delta.x() : delta.y(), 0};
    }
    return delta;
}

double wheelZoom(double angleDelta, bool inverted) {
    return std::exp((inverted ? -angleDelta : angleDelta) * kWheelZoomPerAngle);
}

QPointF Wheel::scroll(QPointF pixelDelta, QPointF angleDelta, bool shift) {
    return wheelScroll(pixelDelta, angleDelta, shift);
}

double Wheel::zoom(double angleDelta, bool inverted) { return wheelZoom(angleDelta, inverted); }

}  // namespace emerick::app
