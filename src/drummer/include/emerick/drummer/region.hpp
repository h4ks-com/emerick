#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <nlohmann/json.hpp>
#include <span>
#include <string_view>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"

namespace emerick::drummer {

inline constexpr double kMinRegionSwing = 50.0;
inline constexpr double kMaxRegionSwing = 75.0;

// The right hand a region asks for by name: the groove's own, then each RightHand in order.
inline constexpr auto kRightHandNames = std::to_array<std::string_view>({"auto", "hats", "ride"});
inline constexpr auto kRightHandTitles =
    std::to_array<std::string_view>({"Let the groove choose", "Play the hats", "Play the ride"});

// Each TimeFeel by name, in order.
inline constexpr auto kFeelNames = std::to_array<std::string_view>({"normal", "half", "double"});
inline constexpr auto kFeelTitles =
    std::to_array<std::string_view>({"Play in normal time", "Play in half time", "Play in double time"});

// A drummer region on the timeline and what it plays; nothing plays outside it. A region that is not performed, such
// as one already turned into MIDI, still counts as the neighbor of the regions around it.
struct Region {
    core::Ticks start = 0;
    core::Ticks length = 0;
    Settings settings;
    bool performed = true;
    bool operator==(const Region&) const = default;
};

nlohmann::json settingsToJson(const Settings& settings);
// Keys the data leaves out keep their defaults, values out of range come back within it, and a region without a seed of
// its own plays fallbackSeed.
Settings settingsFromJson(const nlohmann::json& data, std::uint32_t fallbackSeed);

// The regions in time order, each cut where the next one starts, so overlapping regions play one after the other.
std::vector<Region> arranged(std::vector<Region> regions);

// The song the region at index of arranged regions walks: the bars of the song's grid it covers, from the bar its start
// falls in, at the meter and tempo, and whether another region starts right where it ends or ends right where it
// starts.
Song regionSong(std::span<const Region> regions, std::size_t index, core::Meter meter, double bpm);

// A region's events at song ticks, walked from the bar its start falls in and cut to the region.
std::vector<DrumEvent> placedInRegion(std::span<const DrumEvent> events, const Region& region, core::Meter meter);

// Every performed region's events at song ticks, in time order, each region walked on its own.
std::vector<DrumEvent> regionEvents(const Library& library, std::span<const Region> regions, core::Meter meter,
                                    double bpm);

// regionEvents with each region's walk kept while its walk settings and its song stay the same, so a change to one
// region, or to its swing, humanize or levels alone, walks nothing else again. Any thread.
class WalkCache {
public:
    std::vector<DrumEvent> events(const Library& library, std::span<const Region> regions, core::Meter meter,
                                  double bpm);

private:
    struct Walk {
        const Library* library = nullptr;
        Settings settings;
        Song song;
        Performance performance;
    };

    static constexpr std::size_t kCapacity = 256;

    std::mutex mutex_;
    std::deque<Walk> walks_;
};

}  // namespace emerick::drummer
