#include "emerick/engine/tempo_detection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace emerick::engine {

namespace {

constexpr double kSecondsPerMinute = 60;
constexpr double kPriorOctaves = 1;
constexpr double kStepBpm = 0.05;
constexpr int kMultiples = 4;
constexpr double kBaselineSeconds = 1;
constexpr double kSameTempo = 0.03;
constexpr double kStrongOnset = 0.3;
constexpr double kPulsingLowBand = 0.3;
constexpr double kHitStrengthRate = 200;
constexpr double kHitWidthSeconds = 0.025;
constexpr double kHitReachWidths = 3;

struct ScoredTempo {
    double bpm = 0;
    double periodicity = 0;
    double score = 0;
};

bool sameTempo(double first, double second) { return std::abs((first / second) - 1) <= kSameTempo; }

// The strength above its mean over the second either side, centered on 0, so a swell does not read as a pulse.
std::vector<double> pulses(std::span<const double> strength, double rate) {
    const auto radius = static_cast<std::size_t>(std::lround(kBaselineSeconds * rate));
    std::vector<double> sums(strength.size() + 1, 0.0);
    std::inclusive_scan(strength.begin(), strength.end(), sums.begin() + 1);
    std::vector<double> above(strength.size());
    for (std::size_t i = 0; i < strength.size(); ++i) {
        const std::size_t from = i > radius ? i - radius : 0;
        const std::size_t to = std::min(strength.size(), i + radius + 1);
        above[i] = std::max(0.0, strength[i] - ((sums[to] - sums[from]) / static_cast<double>(to - from)));
    }
    const double mean = std::ranges::fold_left(above, 0.0, std::plus{}) / static_cast<double>(above.size());
    std::ranges::transform(above, above.begin(), [mean](double value) { return value - mean; });
    return above;
}

std::vector<double> autocorrelation(std::span<const double> signal, std::size_t maxLag) {
    std::vector<double> result(maxLag + 1, 0.0);
    for (std::size_t lag = 0; lag <= maxLag; ++lag) {
        double sum = 0.0;
        for (std::size_t i = 0; i + lag < signal.size(); ++i) {
            sum += signal[i] * signal[i + lag];
        }
        result[lag] = sum / static_cast<double>(signal.size() - lag);
    }
    const double energy = result.front();
    if (energy <= 0.0) {
        return {};
    }
    std::ranges::transform(result, result.begin(), [energy](double value) { return value / energy; });
    return result;
}

double interpolated(const std::vector<double>& values, double at) {
    const auto below = static_cast<std::size_t>(at);
    if (below + 1 >= values.size()) {
        return values[below];
    }
    const double fraction = at - static_cast<double>(below);
    return (values[below] * (1 - fraction)) + (values[below + 1] * fraction);
}

double periodicity(const std::vector<double>& correlation, double rate, double bpm) {
    const double period = kSecondsPerMinute * rate / bpm;
    const auto longest = static_cast<double>(correlation.size() - 1);
    double sum = 0.0;
    int terms = 0;
    for (int multiple = 1; multiple <= kMultiples && multiple * period <= longest; ++multiple) {
        sum += interpolated(correlation, multiple * period);
        ++terms;
    }
    return terms == 0 ? 0.0 : sum / terms;
}

double prior(double bpm) {
    const double octaves = std::log2(bpm / kTempoPriorBpm) / kPriorOctaves;
    return std::exp(-0.5 * octaves * octaves);
}

std::vector<ScoredTempo> tempoGrid(const std::vector<double>& correlation, double rate) {
    const auto steps = static_cast<std::size_t>(std::lround((kMaxDetectedBpm - kMinDetectedBpm) / kStepBpm));
    return std::views::iota(std::size_t{0}, steps + 1) | std::views::transform([&](std::size_t step) {
               const double bpm = kMinDetectedBpm + (static_cast<double>(step) * kStepBpm);
               const double periodic = periodicity(correlation, rate, bpm);
               return ScoredTempo{.bpm = bpm, .periodicity = periodic, .score = periodic * prior(bpm)};
           }) |
           std::ranges::to<std::vector>();
}

std::vector<ScoredTempo> peaksOf(const std::vector<ScoredTempo>& grid) {
    std::vector<ScoredTempo> peaks;
    for (std::size_t i = 0; i < grid.size(); ++i) {
        const double score = grid[i].score;
        if (score > 0 && (i == 0 || score >= grid[i - 1].score) &&
            (i + 1 == grid.size() || score >= grid[i + 1].score)) {
            peaks.push_back(grid[i]);
        }
    }
    std::ranges::sort(peaks, std::greater{}, &ScoredTempo::score);
    return peaks;
}

ScoredTempo bestNear(const std::vector<ScoredTempo>& grid, double bpm) {
    return std::ranges::max(
        grid | std::views::filter([bpm](const ScoredTempo& tempo) { return sameTempo(tempo.bpm, bpm); }), {},
        &ScoredTempo::score);
}

TempoRelation relationOf(double bpm, double best) {
    if (sameTempo(bpm, best / 2)) {
        return TempoRelation::half;
    }
    if (sameTempo(bpm, best * 2)) {
        return TempoRelation::twice;
    }
    return TempoRelation::other;
}

// The kick and bass band when it pulses at the tempo, so a kick on the beat outweighs a louder snare or hat between.
std::span<const double> beatStrength(const OnsetStrength& onsetStrength, double bpm, std::size_t longestLag) {
    const std::span<const double> low = onsetStrength.lowValues;
    if (low.size() != onsetStrength.values.size()) {
        return onsetStrength.values;
    }
    const double rate = onsetStrength.valuesPerSecond;
    const std::vector<double> centered = pulses(low, rate);
    const std::vector<double> correlation = autocorrelation(centered, std::min(longestLag, centered.size() / 2));
    return !correlation.empty() && periodicity(correlation, rate, bpm) >= kPulsingLowBand ? low : onsetStrength.values;
}

std::optional<double> firstBeat(std::span<const double> strength, const std::vector<double>& centered, double rate,
                                double bpm) {
    const double strongest = std::ranges::max(strength);
    if (strongest <= 0) {
        return std::nullopt;
    }
    const double period = kSecondsPerMinute * rate / bpm;
    const auto alignment = [&](std::size_t phase) {
        double sum = 0.0;
        for (std::size_t beat = 0;; ++beat) {
            const auto at = static_cast<std::size_t>(
                std::lround(static_cast<double>(phase) + (static_cast<double>(beat) * period)));
            if (at >= centered.size()) {
                return sum;
            }
            sum += centered[at];
        }
    };
    const auto phases = std::views::iota(std::size_t{0}, static_cast<std::size_t>(std::ceil(period)));
    const auto phase = static_cast<double>(std::ranges::max(phases, {}, alignment));
    const auto strong = static_cast<double>(
        std::ranges::find_if(strength, [&](double value) { return value >= kStrongOnset * strongest; }) -
        strength.begin());
    const double beats = std::max(0.0, std::round((strong - phase) / period));
    return (phase + (beats * period)) / rate;
}

}  // namespace

TempoEstimate estimateTempo(const OnsetStrength& onsetStrength, std::size_t count) {
    const std::span<const double> strength = onsetStrength.values;
    const double rate = onsetStrength.valuesPerSecond;
    if (strength.size() < 2 || rate <= 0 || count == 0) {
        return {};
    }
    const std::vector<double> centered = pulses(strength, rate);
    const auto longest = static_cast<std::size_t>(std::ceil(kMultiples * kSecondsPerMinute * rate / kMinDetectedBpm));
    const std::vector<double> correlation = autocorrelation(centered, std::min(longest, centered.size() / 2));
    if (correlation.empty()) {
        return {};
    }
    const std::vector<ScoredTempo> grid = tempoGrid(correlation, rate);
    std::vector<ScoredTempo> chosen;
    for (const ScoredTempo& peak : peaksOf(grid)) {
        if (chosen.size() == count) {
            break;
        }
        if (std::ranges::none_of(chosen, [&](const ScoredTempo& tempo) { return sameTempo(tempo.bpm, peak.bpm); })) {
            chosen.push_back(peak);
        }
    }
    if (chosen.empty()) {
        return {};
    }
    const double best = chosen.front().bpm;
    for (const double relative : std::array{best / 2, best * 2}) {
        if (relative < kMinDetectedBpm || relative > kMaxDetectedBpm ||
            std::ranges::any_of(chosen, [&](const ScoredTempo& tempo) { return sameTempo(tempo.bpm, relative); })) {
            continue;
        }
        if (const ScoredTempo near = bestNear(grid, relative); near.score > 0) {
            chosen.push_back(near);
        }
    }
    std::ranges::sort(chosen | std::views::drop(1), std::greater{}, &ScoredTempo::score);
    std::vector<TempoCandidate> candidates =
        chosen | std::views::transform([best](const ScoredTempo& tempo) {
            return TempoCandidate{.bpm = tempo.bpm,
                                  .confidence = std::clamp(tempo.periodicity, 0.0, 1.0),
                                  .relation = relationOf(tempo.bpm, best)};
        }) |
        std::ranges::to<std::vector>();
    candidates.front().relation = TempoRelation::best;
    const std::span<const double> beats = beatStrength(onsetStrength, best, longest);
    return {.candidates = std::move(candidates),
            .firstBeatSeconds = firstBeat(beats, pulses(beats, rate), rate, best).transform([&](double seconds) {
                return onsetStrength.startSeconds + seconds;
            })};
}

OnsetStrength strengthFromHits(std::span<const Hit> hits) {
    if (hits.empty()) {
        return {};
    }
    const double width = kHitWidthSeconds * kHitStrengthRate;
    const double reach = kHitReachWidths * width;
    const double start = std::ranges::min(hits, {}, &Hit::seconds).seconds - (reach / kHitStrengthRate);
    const double end = std::ranges::max(hits, {}, &Hit::seconds).seconds;
    std::vector<double> values(static_cast<std::size_t>(std::ceil(((end - start) * kHitStrengthRate) + reach)) + 1,
                               0.0);
    for (const Hit& hit : hits) {
        const double center = (hit.seconds - start) * kHitStrengthRate;
        const auto first = static_cast<std::size_t>(std::max(0.0, std::ceil(center - reach)));
        const auto last = std::min(values.size() - 1, static_cast<std::size_t>(center + reach));
        for (std::size_t i = first; i <= last; ++i) {
            const double distance = (static_cast<double>(i) - center) / width;
            values[i] += hit.weight * std::exp(-0.5 * distance * distance);
        }
    }
    return {.values = std::move(values), .lowValues = {}, .valuesPerSecond = kHitStrengthRate, .startSeconds = start};
}

}  // namespace emerick::engine
