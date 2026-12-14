#include "emerick/app/wheel.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace emerick::app;
using Catch::Approx;

TEST_CASE("a wheel scrolls by its angle units and a trackpad by its pixels") {
    CHECK(wheelScroll({}, {0, 120}, false) == QPointF{0, 120 * kWheelPixelsPerAngle});
    CHECK(wheelScroll({3, -7}, {0, 120}, false) == QPointF{3, -7});
    CHECK(wheelScroll({}, {-120, 0}, false) == QPointF{-120 * kWheelPixelsPerAngle, 0});
}

TEST_CASE("Shift turns a vertical wheel sideways only where the system has not already") {
    CHECK(wheelScroll({}, {0, -120}, true) == QPointF{-120 * kWheelPixelsPerAngle, 0});
    CHECK(wheelScroll({}, {-120, 0}, true) == QPointF{-120 * kWheelPixelsPerAngle, 0});
    CHECK(wheelScroll({}, {-120, -120}, true) == QPointF{-120 * kWheelPixelsPerAngle, 0});
}

TEST_CASE("a zoom delta flipped by natural scrolling flips back") {
    CHECK(wheelZoom(120, false) > 1);
    CHECK(wheelZoom(120, true) < 1);
    CHECK(wheelZoom(120, false) * wheelZoom(120, true) == Approx(1));
    CHECK(wheelZoom(0, true) == Approx(1));
}
