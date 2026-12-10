#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "emerick/core/part_sync.hpp"
#include "emerick/core/time.hpp"

namespace emerick::engine {

using core::PartSync;
using core::Ticks;

struct TimeRange {
    Ticks start = 0;
    Ticks end = 0;

    bool operator==(const TimeRange&) const = default;
};

// A part of a dynamic song to move to. A looping part repeats until the next change, and via plays once on the way.
struct PartChange {
    TimeRange part;
    bool loops = true;
    std::optional<TimeRange> via;
    PartSync sync = PartSync::bar;
};

// The frames a clip fades out over when a part change leaves it before its end. About 5 ms at 48 kHz, long enough that
// a cut never clicks and short enough that it sounds like a cut.
inline constexpr core::Frames kDeclickFrames = 256;

// Where a part can go on its own when it reaches its end, picked at random in proportion to chance.
struct FollowAction {
    TimeRange to;
    bool loops = true;
    std::optional<TimeRange> via;
    std::uint32_t chance = 1;
};

// A part of the song with what it does on its own when it reaches its end.
struct SessionPart {
    TimeRange range;
    std::vector<FollowAction> follows;
};

inline constexpr std::uint64_t kDefaultFollowSeed = 0x9E3779B97F4A7C15ULL;

// We draw with splitmix64 because the realtime state has no room for the 2.5 KB state of core's mt19937.
std::uint64_t nextRandom(std::uint64_t& state);

// The action a random draw picks, or null when no action has a chance above zero.
const FollowAction* pickFollow(std::span<const FollowAction> actions, std::uint64_t& random);

}  // namespace emerick::engine
