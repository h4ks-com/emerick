#include "dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>

#include "emerick/core/time.hpp"
#include "emerick/drummer/kit.hpp"
#include "emerick/drummer/library.hpp"
#include "emerick/drummer/performer.hpp"

namespace emerick::drummer {

namespace {

// A pattern's strong hits, the velocity kStrongShare of its hits stay under, play at kMidPeakVelocity at loudness 0.5,
// kLoudnessRatio times louder or softer for each half of the range up to kLoudPeakLoudness, then rise in a line to
// kFullPeakVelocity at full loudness.
constexpr double kMidPeakVelocity = 95.0;
constexpr double kLoudnessRatio = 1.5;
constexpr double kLoudPeakLoudness = 0.75;
constexpr double kFullPeakVelocity = 126.0;
constexpr double kStrongShare = 0.9;
constexpr double kSoftKnee = 110.0;

constexpr double kSparsestComplexity = 0.15;
constexpr double kSparseComplexity = 0.3;
constexpr double kBusyComplexity = 0.7;
// A busy bar adds a ghost on each step the recording's drummer ghosted on in at least this share of its bars.
constexpr double kGhostShare = 0.2;

double peakVelocity(double loudness) {
    const auto curve = [](double at) { return kMidPeakVelocity * std::pow(kLoudnessRatio, (at - 0.5) * 2.0); };
    const double clamped = std::clamp(loudness, 0.0, 1.0);
    if (clamped <= kLoudPeakLoudness) {
        return curve(clamped);
    }
    const double past = (clamped - kLoudPeakLoudness) / (1.0 - kLoudPeakLoudness);
    return curve(kLoudPeakLoudness) + (past * (kFullPeakVelocity - curve(kLoudPeakLoudness)));
}

double withinRange(KitPiece piece, double velocity) {
    return piece == KitPiece::SnareGhost ? std::min(velocity, static_cast<double>(kGhostMaxVelocity)) : velocity;
}

bool isDrum(KitPiece piece) { return !keepsTime(piece) && piece != KitPiece::Crash && piece != KitPiece::Crash2; }

const Bar& barOf(const Library& library, const Pattern& pattern, int barOfPattern) {
    return library.bars.at(pattern.firstBar + static_cast<std::size_t>(barOfPattern));
}

// How often the grooves the filter takes ghosted on each 16th step of their bars, and how softly.
template <typename Filter>
Ghosts ghostsIn(const Library& library, const Pattern& pattern, Filter takes) {
    const core::Ticks steps = core::ticksPerBar(pattern.meter) / kSixteenth;
    Ghosts ghosts{.family = pattern.family, .share = std::vector<double>(static_cast<std::size_t>(steps), 0.0)};
    int bars = 0;
    int count = 0;
    for (const Pattern& each : library.patterns) {
        if (each.kind != PatternKind::Beat || each.bars != 1 || each.meter != pattern.meter || !takes(each)) {
            continue;
        }
        ++bars;
        for (const Hit& hit : barOf(library, each, 0).hits) {
            if (hit.piece == KitPiece::SnareGhost) {
                const core::Ticks step = sixteenthStep(hit.offset);
                ghosts.share.at(static_cast<std::size_t>(std::clamp<core::Ticks>(step, 0, steps - 1))) += 1.0;
                ghosts.velocity += hit.velocity;
                ++count;
            }
        }
    }
    for (double& share : ghosts.share) {
        share /= std::max(1, bars);
    }
    ghosts.velocity /= std::max(1, count);
    return ghosts;
}

}  // namespace

core::Ticks sixteenthStep(core::Ticks inBar) {
    return static_cast<core::Ticks>(std::floor((static_cast<double>(inBar) + kSixteenth / 2.0) / kSixteenth));
}

double softened(double velocity) {
    // We ease toward one below the top, so even a rounded hit never sits on the top a hard clamp would leave it at.
    constexpr double kRoom = kMaxVelocity - 1 - kSoftKnee;
    return velocity <= kSoftKnee ? velocity : kSoftKnee + (kRoom * std::tanh((velocity - kSoftKnee) / kRoom));
}

Dynamics::Dynamics(const Library& library, const Settings& settings)
    : library_(&library), loudness_(settings.loudness), complexity_(settings.complexity) {}

double Dynamics::landing() const { return peakVelocity(loudness_); }

void Dynamics::strike(std::vector<Stroke>& strokes, std::size_t pattern, int barOfPattern,
                      std::optional<std::size_t> timeFrom, double stretch) {
    const auto add = [&](std::size_t from, auto keep) {
        const double factor = scale(from);
        for (const Hit& hit : barOf(*library_, library_->patterns.at(from), barOfPattern).hits) {
            if (keep(hit.piece)) {
                strokes.push_back({.offset = hit.offset,
                                   .piece = hit.piece,
                                   .velocity = withinRange(hit.piece, hit.velocity * factor),
                                   .stretch = stretch});
            }
        }
    };
    if (timeFrom) {
        add(pattern, [](KitPiece piece) { return !keepsTime(piece); });
        add(*timeFrom, [](KitPiece piece) { return keepsTime(piece); });
    } else {
        add(pattern, [](KitPiece) { return true; });
    }
}

void Dynamics::gate(std::vector<Stroke>& strokes, std::size_t pattern, double stretch) {
    const Pattern& groove = library_->patterns.at(pattern);
    if (complexity_ < kSparseComplexity) {
        const core::Ticks beat = core::kTicksPerQuarter * 4 / groove.meter.denominator / kSixteenth;
        const core::Ticks stride = complexity_ < kSparsestComplexity ? beat : std::min<core::Ticks>(beat, 2);
        std::erase_if(strokes, [&](const Stroke& stroke) {
            return stroke.piece == KitPiece::SnareGhost ||
                   (keepsTime(stroke.piece) && sixteenthStep(stroke.offset) % stride != 0);
        });
    }
    if (complexity_ <= kBusyComplexity) {
        return;
    }
    const Ghosts& ghosts = ghostsOf(groove);
    const double velocity = withinRange(KitPiece::SnareGhost, ghosts.velocity * scale(pattern));
    for (std::size_t step = 0; step < ghosts.share.size(); ++step) {
        const core::Ticks at = static_cast<core::Ticks>(step) * kSixteenth;
        const bool taken = std::ranges::any_of(strokes, [&](const Stroke& stroke) {
            return isDrum(stroke.piece) && std::abs(stroke.offset - at) <= kSixteenth / 2;
        });
        if (ghosts.share[step] >= kGhostShare && !taken) {
            strokes.push_back({.offset = at, .piece = KitPiece::SnareGhost, .velocity = velocity, .stretch = stretch});
        }
    }
}

// A pattern recorded soft or loud plays at the region's loudness, its strong hits scaled to the loudness's peak.
double Dynamics::scale(std::size_t pattern) {
    const auto found = std::ranges::find(scales_, pattern, &std::pair<std::size_t, double>::first);
    if (found != scales_.end()) {
        return found->second;
    }
    const Pattern& played = library_->patterns.at(pattern);
    std::vector<int> velocities;
    for (int bar = 0; bar < played.bars; ++bar) {
        for (const Hit& hit : barOf(*library_, played, bar).hits) {
            velocities.push_back(hit.velocity);
        }
    }
    double factor = 1.0;
    if (!velocities.empty()) {
        const auto strong =
            velocities.begin() + static_cast<std::ptrdiff_t>(kStrongShare * static_cast<double>(velocities.size() - 1));
        std::ranges::nth_element(velocities, strong);
        factor = peakVelocity(loudness_) / *strong;
    }
    scales_.emplace_back(pattern, factor);
    return factor;
}

// The ghosts of the pattern's recording, or of its style when that drummer played none.
const Ghosts& Dynamics::ghostsOf(const Pattern& pattern) {
    const auto found = std::ranges::find(ghosts_, pattern.family, &Ghosts::family);
    if (found != ghosts_.end()) {
        return *found;
    }
    Ghosts ghosts = ghostsIn(*library_, pattern, [&](const Pattern& each) { return each.family == pattern.family; });
    if (ghosts.velocity <= 0.0) {
        ghosts = ghostsIn(*library_, pattern, [&](const Pattern& each) { return each.style == pattern.style; });
    }
    return ghosts_.emplace_back(std::move(ghosts));
}

}  // namespace emerick::drummer
