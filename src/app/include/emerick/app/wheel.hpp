#pragma once

#include <QObject>
#include <QPointF>

namespace emerick::app {

// How far content moves, in pixels, for one wheel event. A trackpad reports pixels and a wheel reports angle units.
inline constexpr double kWheelPixelsPerAngle = 0.5;
inline constexpr double kWheelZoomPerAngle = 0.002;
inline constexpr double kWheelStepsPerPixel = 0.1;
// We reverse a mouse wheel's sideways delta on macOS, where a thumb or tilt wheel otherwise scrolls against the hand.
#ifdef Q_OS_MACOS
inline constexpr bool kWheelFlipsSideways = true;
#else
inline constexpr bool kWheelFlipsSideways = false;
#endif

class Wheel : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // The pixels to move content for a wheel event. Positive moves the content right or down, so a view subtracts them
    // from its scroll position. macOS turns Shift plus the wheel into a horizontal delta and other systems keep it
    // vertical, so with Shift we scroll sideways by the horizontal delta, or by the vertical one where there is none.
    // We tell a mouse wheel from a trackpad by its scroll phase, which only a trackpad reports.
    Q_INVOKABLE [[nodiscard]] static QPointF scroll(QPointF pixelDelta, QPointF angleDelta, bool shift,
                                                    bool mouseWheel);
    // The zoom factor for a wheel angle delta. A delta flipped by the system's natural scrolling flips back, so the
    // wheel zooms in when its top rolls away from the hand.
    Q_INVOKABLE [[nodiscard]] static double zoom(double angleDelta, bool inverted);
    // How many size steps, such as track heights, a scroll delta in pixels changes.
    Q_INVOKABLE [[nodiscard]] static int sizeSteps(double pixels);
    // The scroll position after moving content by delta pixels, kept within its content.
    Q_INVOKABLE [[nodiscard]] static double scrolled(double position, double delta, double content, double visible);
};

}  // namespace emerick::app
