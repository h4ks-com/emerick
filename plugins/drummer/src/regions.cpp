#include "regions.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "emerick/app/params.hpp"
#include "emerick/app/project_actions.hpp"
#include "emerick/core/overloaded.hpp"
#include "emerick/core/time.hpp"
#include "emerick/drummer/device.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/performer.hpp"
#include "emerick/drummer/plugin.hpp"
#include "emerick/drummer/region.hpp"
#include "emerick/model/document.hpp"
#include "emerick/model/midi_notes.hpp"

namespace emerick::drummer {

namespace {

using app::AppError;
using app::Json;

constexpr std::uint32_t kFnvOffset = 2166136261U;
constexpr std::uint32_t kFnvPrime = 16777619U;

const model::MidiClip* regionClip(const model::Clip& clip) {
    return std::visit(core::Overloaded{[](const model::AudioClip&) -> const model::MidiClip* { return nullptr; },
                                       [](const model::MidiClip& midi) -> const model::MidiClip* { return &midi; }},
                      clip);
}

std::optional<std::size_t> choiceNamed(std::string_view text, std::span<const std::string_view> names,
                                       std::span<const std::string_view> titles) {
    for (std::size_t at = 0; at < names.size(); ++at) {
        if (text == names[at] || text == titles[at]) {
            return at;
        }
    }
    return std::nullopt;
}

double unitParam(const Json& params, const char* key, double current) {
    const double value = app::optionalParam<double>(params, key).value_or(current);
    if (value < 0.0 || value > 1.0) {
        throw AppError(std::string{key} + " runs from 0 to 1");
    }
    return value;
}

}  // namespace

bool playsDrummer(const model::Track& track) {
    return track.kind == kDrummerKind && track.instrument && track.instrument->pluginId == kDrummerPluginId;
}

std::uint32_t seedOf(const model::ClipId& id) {
    std::uint32_t hash = kFnvOffset;
    for (const char letter : id.value) {
        hash = (hash ^ static_cast<std::uint8_t>(letter)) * kFnvPrime;
    }
    return (hash % kMaxSeed) + 1;
}

std::uint32_t freshSeed() {
    std::random_device device;
    return (device() % kMaxSeed) + 1;
}

bool isRegion(const model::MidiClip& clip) {
    return clip.data.is_object() || (clip.notes.empty() && clip.events.empty());
}

std::optional<Region> regionOf(const model::Clip& clip) {
    const model::MidiClip* midi = regionClip(clip);
    if (midi == nullptr || midi->muted) {
        return std::nullopt;
    }
    return Region{.start = midi->start,
                  .length = model::clipSpan(*midi),
                  .settings = settingsFromJson(midi->data, seedOf(midi->id)),
                  .performed = isRegion(*midi)};
}

std::vector<Region> regionsOf(const model::Track& track) {
    return track.clips | std::views::transform(regionOf) |
           std::views::filter([](const std::optional<Region>& region) { return region.has_value(); }) |
           std::views::transform([](const std::optional<Region>& region) { return *region; }) |
           std::ranges::to<std::vector>();
}

std::vector<RegionRef> regionsIn(const app::ProjectController& controller, const app::Nav& nav, const Json& params) {
    std::vector<RegionRef> regions;
    if (!params.contains("clip") && nav.selectedClips().isEmpty()) {
        return regions;
    }
    for (const model::ClipId& id : app::targetClips(controller, nav, params)) {
        for (const model::Track& track : controller.project().document().tracks | std::views::filter(playsDrummer)) {
            const bool holds = std::ranges::any_of(track.clips, [&](const model::Clip& clip) {
                const model::MidiClip* midi = regionClip(clip);
                return midi != nullptr && midi->id == id && isRegion(*midi);
            });
            if (holds) {
                regions.push_back({.track = track.id, .clip = id});
            }
        }
    }
    return regions;
}

std::vector<RegionRef> targetRegions(const app::ProjectController& controller, const app::Nav& nav,
                                     const Json& params) {
    std::vector<RegionRef> regions = regionsIn(controller, nav, params);
    if (regions.empty()) {
        throw AppError("select a drummer region, or pass clip with one");
    }
    return regions;
}

Settings regionSettings(const model::Document& document, const RegionRef& region) {
    const model::Track& track = *model::findTrack(document, region.track);
    for (const model::Clip& clip : track.clips) {
        if (const model::MidiClip* midi = regionClip(clip); midi != nullptr && midi->id == region.clip) {
            return settingsFromJson(midi->data, seedOf(midi->id));
        }
    }
    throw AppError("the drummer track holds no clip " + region.clip.value);
}

void editRegion(app::ProjectController& controller, const RegionRef& region, const std::string& name,
                const std::function<void(Settings&)>& edit) {
    Settings settings = regionSettings(controller.project().document(), region);
    edit(settings);
    const Json data = settingsToJson(settings);
    app::editTrack(controller, region.track, name, [&](model::Track& track) {
        for (model::Clip& clip : track.clips) {
            std::visit(core::Overloaded{[](model::AudioClip&) {},
                                        [&](model::MidiClip& midi) {
                                            if (midi.id == region.clip) {
                                                midi.data = data;
                                            }
                                        }},
                       clip);
        }
    });
}

void applyParams(Settings& settings, const Json& params) {
    if (const auto style = app::optionalParam<std::string>(params, "style")) {
        const auto found = choiceNamed(*style, kStyleNames, kStyleTitles);
        if (!found) {
            throw AppError("style " + *style + " is none of the drummer's styles, such as Rock, Funk or Jazz");
        }
        settings.style = static_cast<Style>(*found);
    }
    settings.complexity = unitParam(params, "complexity", settings.complexity);
    settings.loudness = unitParam(params, "loudness", settings.loudness);
    settings.fillAmount = unitParam(params, "fillAmount", settings.fillAmount);
    settings.humanize = unitParam(params, "humanize", settings.humanize);
    if (const auto fillBars = app::optionalParam<int>(params, "fillBars")) {
        if (*fillBars < 1 || *fillBars > 2) {
            throw AppError("fillBars is 1 or 2");
        }
        settings.fillBars = *fillBars;
    }
    if (const auto swing = app::optionalParam<double>(params, "swing")) {
        if (*swing < kMinRegionSwing || *swing > kMaxRegionSwing) {
            throw AppError("swing runs from 50, straight, to 75");
        }
        settings.swing = *swing;
    }
    if (const auto seed = app::optionalParam<std::int64_t>(params, "seed")) {
        if (*seed < 1 || std::cmp_greater(*seed, kMaxSeed)) {
            throw AppError("seed runs from 1 to " + std::to_string(kMaxSeed));
        }
        settings.seed = static_cast<std::uint32_t>(*seed);
    }
    if (const auto hand = app::optionalParam<std::string>(params, "rightHand")) {
        const auto* const found = std::ranges::find(kRightHandNames, *hand);
        if (found == kRightHandNames.end()) {
            throw AppError("rightHand is auto, hats or ride");
        }
        const auto choice = static_cast<std::size_t>(found - kRightHandNames.begin());
        settings.rightHand = choice == 0 ? std::nullopt : std::optional{static_cast<RightHand>(choice - 1)};
    }
    if (const auto feel = app::optionalParam<std::string>(params, "feel")) {
        const auto* const found = std::ranges::find(kFeelNames, *feel);
        if (found == kFeelNames.end()) {
            throw AppError("feel is normal, half or double");
        }
        settings.feel = static_cast<TimeFeel>(found - kFeelNames.begin());
    }
    const auto piece = app::optionalParam<std::string>(params, "piece");
    if (!piece && (params.contains("on") || params.contains("level"))) {
        throw AppError("pass piece with on or level");
    }
    if (piece) {
        const auto found = choiceNamed(*piece, kKitPieceNames, kKitPieceTitles);
        if (!found) {
            throw AppError("piece " + *piece + " is none of the kit pieces, such as kick or snare");
        }
        PieceSetting& setting = settings.pieces.at(*found);
        setting.on = app::optionalParam<bool>(params, "on").value_or(setting.on);
        setting.level = unitParam(params, "level", setting.level);
    }
}

model::MidiClip newRegion(core::Ticks at, int bars, core::Meter meter) {
    Settings settings;
    settings.seed = freshSeed();
    model::MidiClip clip;
    clip.start = at;
    clip.length = bars * core::ticksPerBar(meter);
    clip.name = "Drummer";
    clip.data = settingsToJson(settings);
    return clip;
}

}  // namespace emerick::drummer
