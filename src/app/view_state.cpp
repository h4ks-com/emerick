#include "emerick/app/view_state.hpp"

#include <algorithm>
#include <ranges>
#include <string>
#include <vector>

namespace emerick::app {

namespace {

QStringList savedIds(const Json& ids) {
    QStringList found;
    if (!ids.is_array()) {
        return found;
    }
    for (const Json& id : ids) {
        if (id.is_string()) {
            found.append(qs(id.get<std::string>()));
        }
    }
    return found;
}

}  // namespace

Json viewState(const Nav& nav) {
    return {{"pixelsPerTick", nav.pixelsPerTick()},
            {"scrollTicks", nav.scrollTicks()},
            {"trackHeight", nav.trackHeight()},
            {"automationOpen", nav.automationOpen()},
            {"automationLanes", nav.automationLanesJson()},
            {"stripWidths", nav.stripWidthsJson()},
            {"warpTracks",
             nav.warpTracks() | std::views::transform(&QString::toStdString) | std::ranges::to<std::vector>()}};
}

void applyViewState(Nav& nav, const Json& state) {
    if (!state.is_object()) {
        return;
    }
    if (const auto found = state.find("pixelsPerTick"); found != state.end() && found->is_number()) {
        nav.setPixelsPerTick(found->get<double>());
    }
    if (const auto found = state.find("scrollTicks"); found != state.end() && found->is_number()) {
        nav.setScrollTicks(found->get<double>());
    }
    if (const auto found = state.find("trackHeight"); found != state.end() && found->is_number()) {
        nav.setTrackHeight(found->get<int>());
    }
    if (const auto found = state.find("automationOpen"); found != state.end() && found->is_boolean()) {
        nav.setAutomationOpen(found->get<bool>());
    }
    if (const auto found = state.find("automationLanes"); found != state.end() && found->is_object()) {
        QVariantMap lanes;
        for (const auto& [track, params] : found->items()) {
            if (const QStringList shown = savedIds(params); !shown.isEmpty()) {
                lanes.insert(qs(track), shown);
            }
        }
        nav.setAutomationLanes(lanes);
    }
    QVariantMap widths;
    if (const auto found = state.find("stripWidths"); found != state.end() && found->is_object()) {
        for (const auto& [track, width] : found->items()) {
            if (width.is_number()) {
                widths.insert(qs(track), static_cast<int>(std::clamp(width.get<double>(), double{kMinStripWidth},
                                                                     double{kMaxStripWidth})));
            }
        }
    }
    nav.setStripWidths(widths);
    nav.setWarpTracks(savedIds(state.value("warpTracks", Json::array())));
}

}  // namespace emerick::app
