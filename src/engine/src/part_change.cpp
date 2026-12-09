#include "emerick/engine/part_change.hpp"

#include <numeric>

namespace emerick::engine {

std::uint64_t nextRandom(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t value = state;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31U);
}

const FollowAction* pickFollow(std::span<const FollowAction> actions, std::uint64_t& random) {
    const std::uint64_t total =
        std::accumulate(actions.begin(), actions.end(), std::uint64_t{0},
                        [](std::uint64_t sum, const FollowAction& action) { return sum + action.chance; });
    if (total == 0) {
        return nullptr;
    }
    std::uint64_t draw = nextRandom(random) % total;
    for (const FollowAction& action : actions) {
        if (draw < action.chance) {
            return &action;
        }
        draw -= action.chance;
    }
    return nullptr;
}

}  // namespace emerick::engine
