#include "emerick/core/warp_map.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <vector>

using Catch::Approx;
using namespace emerick::core;

TEST_CASE("warp points must rise in both source and target") {
    CHECK_FALSE(warpError(std::vector<WarpPoint>{{0, 0}, {100, 120}}).has_value());
    CHECK(warpError(std::vector<WarpPoint>{{0, 0}, {100, 0}}).has_value());
    CHECK(warpError(std::vector<WarpPoint>{{100, 0}, {50, 10}}).has_value());
}

TEST_CASE("a warp map plays the audio at its own speed outside its points and stretches between them") {
    const std::vector<WarpPoint> points{{1000, 1100}, {2000, 2600}};
    CHECK(segmentRatios(points) == std::vector<double>{1.5});
    CHECK(sourceAt(points, 600) == Approx(500));
    CHECK(sourceAt(points, 1850) == Approx(1500));
    CHECK(sourceAt(points, 3600) == Approx(3000));
    CHECK(targetAt(points, sourceAt(points, 2222)) == Approx(2222));
    CHECK(sourceAt({}, 42) == Approx(42));
}
