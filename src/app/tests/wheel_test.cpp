#include "emerick/app/wheel.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace emerick::app;
using Catch::Approx;

TEST_CASE("a wheel scrolls by its angle units and a trackpad by its pixels") {
    CHECK(Wheel::scroll({}, {0, 120}, false, true) == QPointF{0, 120 * kWheelPixelsPerAngle});
    CHECK(Wheel::scroll({3, -7}, {0, 120}, false, false) == QPointF{3, -7});
    CHECK(Wheel::scroll({}, {-120, 0}, false, false) == QPointF{-120 * kWheelPixelsPerAngle, 0});
}

TEST_CASE("a sideways mouse wheel scrolls the other way on macOS, and a trackpad swipe keeps its direction") {
    const double side = kWheelFlipsSideways ? -1 : 1;
    CHECK(Wheel::scroll({}, {-120, 0}, false, true) == QPointF{side * -120 * kWheelPixelsPerAngle, 0});
    CHECK(Wheel::scroll({-5, 0}, {-120, 0}, false, false) == QPointF{-5, 0});
    CHECK(Wheel::scroll({}, {0, -120}, false, true) == QPointF{0, -120 * kWheelPixelsPerAngle});
}

TEST_CASE("Shift turns a vertical wheel sideways only where the system has not already") {
    CHECK(Wheel::scroll({}, {0, -120}, true, true) == QPointF{-120 * kWheelPixelsPerAngle, 0});
    CHECK(Wheel::scroll({}, {-120, 0}, true, true) == QPointF{-120 * kWheelPixelsPerAngle, 0});
    CHECK(Wheel::scroll({}, {-120, -120}, true, true) == QPointF{-120 * kWheelPixelsPerAngle, 0});
}

TEST_CASE("a zoom delta flipped by natural scrolling flips back") {
    CHECK(Wheel::zoom(120, false) > 1);
    CHECK(Wheel::zoom(120, true) < 1);
    CHECK(Wheel::zoom(120, false) * Wheel::zoom(120, true) == Approx(1));
    CHECK(Wheel::zoom(0, true) == Approx(1));
}

TEST_CASE("a scroll position stays within its content") {
    CHECK(Wheel::scrolled(100, 30, 1000, 200) == 70);
    CHECK(Wheel::scrolled(10, 30, 1000, 200) == 0);
    CHECK(Wheel::scrolled(790, -30, 1000, 200) == 800);
    CHECK(Wheel::scrolled(0, -30, 100, 200) == 0);
    CHECK(Wheel::sizeSteps(25) == 3);
}
