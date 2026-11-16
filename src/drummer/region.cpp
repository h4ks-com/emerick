#include "emerick/drummer/region.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"
#include "emerick/drummer/render.hpp"

namespace emerick::drummer {

namespace {

using Json = nlohmann::json;

double clampedUnit(double value) { return std::clamp(value, 0.0, 1.0); }

template <typename Value>
void read(const Json& data, const char* key, Value& into) {
    const auto found = data.find(key);
    if (found == data.end()) {
        return;
    }
    if constexpr (std::is_same_v<Value, bool>) {
        if (found->is_boolean()) {
            into = found->get<bool>();
        }
    } else if (found->is_number()) {
        into = found->get<Value>();
    }
}

std::optional<std::size_t> nameIndex(const Json& data, const char* key, std::span<const std::string_view> names) {
    const auto found = data.find(key);
    if (found == data.end() || !found->is_string()) {
        return std::nullopt;
    }
    const auto name = std::ranges::find(names, found->get<std::string>());
    return name == names.end() ? std::nullopt : std::optional{static_cast<std::size_t>(name - names.begin())};
}

// A region that starts less than half a bar after another ends follows it, so a region drawn a little off the bar line
// still follows.
bool adjacent(const Region& earlier, const Region& later, core::Ticks bar) {
    const core::Ticks gap = later.start - (earlier.start + earlier.length);
    return gap >= 0 && gap < bar / 2;
}

core::Ticks gridStart(const Region& region, core::Ticks bar) { return region.start / bar * bar; }

Settings walkPart(Settings settings) {
    const Settings defaults;
    settings.swing = defaults.swing;
    settings.humanize = defaults.humanize;
    settings.pieces = defaults.pieces;
    return settings;
}

void sortByTime(std::vector<DrumEvent>& events) {
    std::ranges::stable_sort(events, {}, [](const DrumEvent& event) { return std::pair{event.at, event.piece}; });
}

}  // namespace

Json settingsToJson(const Settings& settings) {
    Json pieces = Json::object();
    for (std::size_t piece = 0; piece < kKitPieceCount; ++piece) {
        pieces[std::string{kKitPieceNames.at(piece)}] = {{"on", settings.pieces.at(piece).on},
                                                         {"level", settings.pieces.at(piece).level}};
    }
    return {
        {"style", kStyleNames.at(index(settings.style))},
        {"complexity", settings.complexity},
        {"loudness", settings.loudness},
        {"fillAmount", settings.fillAmount},
        {"fillBars", settings.fillBars},
        {"rightHand", kRightHandNames.at(settings.rightHand ? static_cast<std::size_t>(*settings.rightHand) + 1 : 0)},
        {"feel", kFeelNames.at(static_cast<std::size_t>(settings.feel))},
        {"swing", settings.swing},
        {"humanize", settings.humanize},
        {"seed", settings.seed},
        {"pieces", pieces}};
}

Settings settingsFromJson(const Json& data, std::uint32_t fallbackSeed) {
    Settings settings;
    settings.seed = fallbackSeed;
    if (!data.is_object()) {
        return settings;
    }
    if (const auto style = nameIndex(data, "style", kStyleNames)) {
        settings.style = static_cast<Style>(*style);
    }
    if (const auto hand = nameIndex(data, "rightHand", kRightHandNames); hand && *hand > 0) {
        settings.rightHand = static_cast<RightHand>(*hand - 1);
    }
    if (const auto feel = nameIndex(data, "feel", kFeelNames)) {
        settings.feel = static_cast<TimeFeel>(*feel);
    }
    read(data, "complexity", settings.complexity);
    read(data, "loudness", settings.loudness);
    read(data, "fillAmount", settings.fillAmount);
    read(data, "fillBars", settings.fillBars);
    read(data, "swing", settings.swing);
    read(data, "humanize", settings.humanize);
    read(data, "seed", settings.seed);
    settings.complexity = clampedUnit(settings.complexity);
    settings.loudness = clampedUnit(settings.loudness);
    settings.fillAmount = clampedUnit(settings.fillAmount);
    settings.fillBars = std::clamp(settings.fillBars, 1, 2);
    settings.swing = std::clamp(settings.swing, kMinRegionSwing, kMaxRegionSwing);
    settings.humanize = clampedUnit(settings.humanize);
    if (const auto pieces = data.find("pieces"); pieces != data.end() && pieces->is_object()) {
        for (std::size_t piece = 0; piece < kKitPieceCount; ++piece) {
            const auto found = pieces->find(std::string{kKitPieceNames.at(piece)});
            if (found != pieces->end() && found->is_object()) {
                PieceSetting& setting = settings.pieces.at(piece);
                read(*found, "on", setting.on);
                read(*found, "level", setting.level);
                setting.level = clampedUnit(setting.level);
            }
        }
    }
    return settings;
}

std::vector<Region> arranged(std::vector<Region> regions) {
    std::ranges::stable_sort(regions, {}, &Region::start);
    for (std::size_t at = 0; at + 1 < regions.size(); ++at) {
        regions[at].length = std::min(regions[at].length, regions[at + 1].start - regions[at].start);
    }
    std::erase_if(regions, [](const Region& region) { return region.length <= 0; });
    return regions;
}

Song regionSong(std::span<const Region> regions, std::size_t index, core::Meter meter, double bpm) {
    const core::Ticks bar = core::ticksPerBar(meter);
    const Region& region = regions[index];
    const core::Ticks span = region.start + region.length - gridStart(region, bar);
    return {.bars = static_cast<int>(std::max<core::Ticks>(1, (span + bar - 1) / bar)),
            .meter = meter,
            .bpm = bpm,
            .fillIntoNext = index + 1 < regions.size() && adjacent(region, regions[index + 1], bar),
            .afterRegion = index > 0 && adjacent(regions[index - 1], region, bar)};
}

std::vector<DrumEvent> placedInRegion(std::span<const DrumEvent> events, const Region& region, core::Meter meter) {
    const core::Ticks first = gridStart(region, core::ticksPerBar(meter));
    std::vector<DrumEvent> placed;
    for (const DrumEvent& event : events) {
        const core::Ticks at = first + event.at;
        if (at >= region.start && at < region.start + region.length) {
            placed.push_back({.at = at, .piece = event.piece, .velocity = event.velocity});
        }
    }
    return placed;
}

std::vector<DrumEvent> regionEvents(const Library& library, std::span<const Region> regions, core::Meter meter,
                                    double bpm) {
    const std::vector<Region> ordered = arranged({regions.begin(), regions.end()});
    std::vector<DrumEvent> events;
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        if (ordered[index].performed) {
            const Performance performance =
                perform(library, ordered[index].settings, regionSong(ordered, index, meter, bpm));
            std::ranges::move(placedInRegion(performance.events, ordered[index], meter), std::back_inserter(events));
        }
    }
    sortByTime(events);
    return events;
}

std::vector<DrumEvent> WalkCache::events(const Library& library, std::span<const Region> regions, core::Meter meter,
                                         double bpm) {
    const std::vector<Region> ordered = arranged({regions.begin(), regions.end()});
    std::vector<DrumEvent> events;
    const std::scoped_lock lock(mutex_);
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        const Region& region = ordered[index];
        if (!region.performed) {
            continue;
        }
        const Song song = regionSong(ordered, index, meter, bpm);
        const Settings walk = walkPart(region.settings);
        auto cached = std::ranges::find_if(walks_, [&](const Walk& each) {
            return each.library == &library && each.settings == walk && each.song == song;
        });
        if (cached == walks_.end()) {
            walks_.push_back({.library = &library,
                              .settings = walk,
                              .song = song,
                              .performance = perform(library, region.settings, song)});
            if (walks_.size() > kCapacity) {
                walks_.pop_front();
            }
            cached = std::prev(walks_.end());
        }
        std::ranges::move(
            placedInRegion(render(library, cached->performance.bars, region.settings, meter), region, meter),
            std::back_inserter(events));
    }
    sortByTime(events);
    return events;
}

}  // namespace emerick::drummer
