#include "selection.hpp"

#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
#include <vector>

using emerick::drummer::pickAt;

TEST_CASE("a pick walks the cumulative weights and needs at least one") {
    const std::vector<double> weights{1.0, 0.0, 3.0};
    CHECK(pickAt(weights, 0.0) == 0);
    CHECK(pickAt(weights, 0.3) == 2);
    CHECK(pickAt(weights, 1.0) == 2);
    CHECK_THROWS_AS(pickAt({}, 0.5), std::invalid_argument);
}
