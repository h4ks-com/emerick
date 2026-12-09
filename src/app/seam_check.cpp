#include "emerick/app/seam_check.hpp"

#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <utility>

#include "emerick/app/project_controller.hpp"
#include "emerick/app/session_mapping.hpp"
#include "emerick/app/stem_export.hpp"
#include "emerick/engine/audio_analysis.hpp"

namespace emerick::app {

namespace {

constexpr engine::Frames kSeamWindow = 1024;
constexpr double kClickRatio = 8;
constexpr double kClickFloor = 0.01;

// The render of a seam starts at the part it leaves and jumps at that part's end, back to its start when the part
// loops, else through the change.
struct Seam {
    const model::Marker* from = nullptr;
    std::optional<engine::PartChange> change;
    std::string name;
};

std::vector<Seam> seams(const model::Document& document) {
    const std::vector<const model::Marker*> parts = model::parts(document);
    std::vector<Seam> found;
    for (const model::Marker* part : parts) {
        if (part->role == model::PartRole::loop && !model::hasLiveFollow(*part)) {
            found.push_back({.from = part, .change = std::nullopt, .name = part->name + " where it loops"});
        }
        for (const model::PartFollow& follow : part->follows | std::views::filter(model::isLive)) {
            const model::Marker* via = follow.via ? model::findMarker(document, *follow.via) : nullptr;
            const model::Marker& to = *model::findMarker(document, follow.to);
            found.push_back(
                {.from = part,
                 .change = partChange(to, core::PartSync::end, via),
                 .name = std::format("{} into {} by follow", part->name, via != nullptr ? via->name : to.name)});
        }
    }
    for (const model::Marker* part : parts) {
        for (const model::PartTrigger& trigger : part->triggers) {
            const model::Marker* via = trigger.via ? model::findMarker(document, *trigger.via) : nullptr;
            const model::Marker& into = via != nullptr ? *via : *part;
            for (const model::Marker* from : parts) {
                // We check an any-part trigger from the loops only, which are the parts it interrupts.
                const bool leaves = model::leavesFrom(trigger, from->id) &&
                                    (trigger.from || (from->role == model::PartRole::loop && from != part));
                if (leaves) {
                    found.push_back({.from = from,
                                     .change = partChange(*part, core::PartSync::end, via),
                                     .name = std::format("{} into {} on {}", from->name, into.name, trigger.event)});
                }
            }
        }
    }
    return found;
}

std::optional<model::PartIssue> clickAt(ProjectController& controller, const Registry& registry,
                                        const model::Document& document, const Seam& seam) {
    const double rate = controller.sampleRate();
    const engine::Frames end = document.tempo.framesBetween(seam.from->at, seam.from->at + seam.from->length, rate);
    registry.checkRenderSeconds(static_cast<double>(end + kSeamWindow) / rate);
    std::vector<std::vector<float>> stereo(2);
    renderFromPart(
        controller, registry, document, *seam.from, end + kSeamWindow,
        [&seam, sent = false](engine::Engine& engine, engine::Frames) mutable {
            if (seam.change && !std::exchange(sent, true)) {
                engine.changePart(*seam.change);
            }
            return OfflineRender::kNoCue;
        },
        [&stereo](const std::vector<std::vector<float>>& chunk) { appendStereo(stereo, chunk); });
    const engine::SeamStep step = engine::seamStep(stereo, static_cast<std::size_t>(end), kSeamWindow);
    if (step.step <= kClickFloor || step.step <= kClickRatio * step.around) {
        return std::nullopt;
    }
    return model::PartIssue{
        .kind = model::PartIssueKind::click,
        .part = seam.from->id,
        .message = std::format("{} clicks: the signal steps {:.2f} at the seam and {:.3f} around it", seam.name,
                               step.step, step.around)};
}

}  // namespace

std::vector<model::PartIssue> seamClicks(ProjectController& controller, const Registry& registry,
                                         const model::Document& document) {
    std::vector<model::PartIssue> clicks;
    for (const Seam& seam : seams(document)) {
        if (auto click = clickAt(controller, registry, document, seam)) {
            clicks.push_back(*std::move(click));
        }
    }
    return clicks;
}

}  // namespace emerick::app
