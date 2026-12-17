#include "emerick/engine/onsets.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "emerick/engine/audio_analysis.hpp"
#include "emerick/engine/pitch.hpp"
#include "emerick/engine/spectrum.hpp"

namespace emerick::engine {

namespace {

constexpr std::size_t kFrame = 1024;
constexpr std::size_t kHop = 256;
// Log compression weight on magnitudes scaled so a full scale sine reads 1, so quiet partials count as well as loud
// ones.
constexpr double kCompression = 1000.0;
constexpr double kLowBandHz = 150.0;
constexpr double kThresholdSeconds = 0.1;
constexpr std::size_t kPeakRadius = 2;
constexpr double kRiseBlockSeconds = 0.001;
constexpr double kSilentEnergy = 1e-9;
constexpr float kMinus50DbfsPeak = 0.003F;
constexpr double kAudibleSeconds = 0.05;
constexpr double kPitchDelaySeconds = 0.02;
constexpr double kPitchSeconds = 0.08;
constexpr double kPitchedConfidence = 0.8;
constexpr double kOneVoiceConfidence = 0.93;

bool cancelled(const OnsetOptions& options) {
    return options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed);
}

struct SpectralFlux {
    std::vector<double> all;
    std::vector<double> low;
};

// The flux of frame i, centered on sample i * kHop: the sum of the rises of the compressed magnitude of every bin, and
// of the bins below kLowBandHz alone. We stop before a frame runs past the end, since the cut to silence there spreads
// into every bin and reads as an attack.
SpectralFlux spectralFlux(std::span<const float> mono, double sampleRate, const OnsetOptions& options) {
    const std::size_t frames = mono.size() > kFrame / 2 ? ((mono.size() - kFrame / 2) / kHop) + 1 : 1;
    const auto lowBins = static_cast<std::size_t>(std::ceil(kLowBandHz * static_cast<double>(kFrame) / sampleRate));
    SpectralFlux flux{.all = std::vector<double>(frames, 0.0), .low = std::vector<double>(frames, 0.0)};
    std::vector<float> frame(kFrame);
    std::vector<double> previous(kFrame / 2 + 1, 0.0);
    const double scale = 4.0 / static_cast<double>(kFrame);
    for (std::size_t index = 0; index < frames && !cancelled(options); ++index) {
        const auto start = (static_cast<std::int64_t>(index) * static_cast<std::int64_t>(kHop)) -
                           static_cast<std::int64_t>(kFrame / 2);
        for (std::size_t i = 0; i < kFrame; ++i) {
            const std::int64_t at = start + static_cast<std::int64_t>(i);
            frame[i] = at < 0 || std::cmp_greater_equal(at, mono.size()) ? 0.0F : mono[static_cast<std::size_t>(at)];
        }
        const std::vector<double> power = powerSpectrum(frame);
        for (std::size_t bin = 0; bin < power.size(); ++bin) {
            const double level = std::log1p(kCompression * scale * std::sqrt(power[bin]));
            const double rise = std::max(0.0, level - previous[bin]);
            flux.all[index] += rise;
            if (bin < lowBins) {
                flux.low[index] += rise;
            }
            previous[bin] = level;
        }
    }
    return flux;
}

// The larger of the median and the mean of the flux around index: the median follows a steady texture, and the mean
// keeps the ripples right after a strong attack from counting as attacks of their own.
double thresholdAt(std::span<const double> flux, std::size_t index, std::size_t radius, std::vector<double>& scratch) {
    const std::size_t from = index > radius ? index - radius : 0;
    const std::span<const double> around = flux.subspan(from, std::min(flux.size(), index + radius + 1) - from);
    scratch.assign(around.begin(), around.end());
    const auto middle = scratch.begin() + static_cast<std::ptrdiff_t>(scratch.size() / 2);
    std::ranges::nth_element(scratch, middle);
    const double mean = std::ranges::fold_left(around, 0.0, std::plus{}) / static_cast<double>(around.size());
    return std::max(*middle, mean);
}

// Whether the sound after the frame peaks above the noise floor of a quiet recording.
bool audible(std::span<const float> mono, std::int64_t frame, double sampleRate) {
    const auto start = static_cast<std::size_t>(std::max<std::int64_t>(frame, 0));
    const std::size_t end = std::min(mono.size(), start + static_cast<std::size_t>(kAudibleSeconds * sampleRate));
    const auto magnitude = [](float sample) { return std::abs(sample); };
    return start < end &&
           magnitude(std::ranges::max(mono.subspan(start, end - start), {}, magnitude)) >= kMinus50DbfsPeak;
}

// The first sample of the steepest rise of energy between from and to, measured over blocks of about a millisecond,
// and within that block the first sample that reaches half the block's peak.
std::int64_t attackStart(std::span<const float> mono, std::int64_t from, std::int64_t to, double sampleRate) {
    const auto block = std::max<std::int64_t>(8, std::llround(kRiseBlockSeconds * sampleRate));
    from = std::max<std::int64_t>(from, 0);
    to = std::min<std::int64_t>(to, static_cast<std::int64_t>(mono.size()));
    const auto energy = [&](std::int64_t start) {
        double sum = 0.0;
        for (std::int64_t i = std::max<std::int64_t>(start, 0); i < std::min(start + block, to); ++i) {
            sum += static_cast<double>(mono[static_cast<std::size_t>(i)]) * mono[static_cast<std::size_t>(i)];
        }
        return std::log((sum / static_cast<double>(block)) + kSilentEnergy);
    };
    std::int64_t best = from;
    double bestRise = 0.0;
    for (std::int64_t start = from; start < to; start += block / 2) {
        const double rise = energy(start) - energy(start - block);
        if (start == from || rise > bestRise) {
            bestRise = rise;
            best = start;
        }
    }
    const std::int64_t end = std::min(best + block, to);
    float peak = 0.0F;
    for (std::int64_t i = best; i < end; ++i) {
        peak = std::max(peak, std::abs(mono[static_cast<std::size_t>(i)]));
    }
    for (std::int64_t i = best; i < end; ++i) {
        if (std::abs(mono[static_cast<std::size_t>(i)]) >= peak / 2) {
            return i;
        }
    }
    return best;
}

std::optional<PitchReading> pitchAfter(std::span<const float> mono, std::int64_t frame, std::int64_t next,
                                       double sampleRate) {
    const std::int64_t start = frame + static_cast<std::int64_t>(std::llround(kPitchDelaySeconds * sampleRate));
    const std::int64_t end = std::min({start + static_cast<std::int64_t>(std::llround(kPitchSeconds * sampleRate)),
                                       next, static_cast<std::int64_t>(mono.size())});
    if (end - start < static_cast<std::int64_t>(kFrame)) {
        return std::nullopt;
    }
    return detectPitch(mono.subspan(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)),
                       sampleRate);
}

}  // namespace

std::vector<Onset> detectOnsets(const Channels& channels, double sampleRate, const OnsetOptions& options) {
    if (channels.empty() || channels.front().empty()) {
        return {};
    }
    const std::vector<float> mono = monoMix(channels);
    std::vector<double> flux = spectralFlux(mono, sampleRate, options).all;
    const double strongest = std::ranges::max(flux);
    if (strongest <= 0.0 || cancelled(options)) {
        return {};
    }
    std::ranges::transform(flux, flux.begin(), [strongest](double value) { return value / strongest; });

    const double sensitivity = std::clamp(options.sensitivity, 0.0, 1.0);
    const double delta = 0.01 + (0.25 * (1.0 - sensitivity) * (1.0 - sensitivity));
    const auto radius = static_cast<std::size_t>(std::lround(kThresholdSeconds * sampleRate / kHop));
    const auto minGap = static_cast<std::int64_t>(std::llround(options.minGapSeconds * sampleRate));
    std::vector<double> scratch;
    std::vector<Onset> onsets;
    for (std::size_t index = 0; index < flux.size(); ++index) {
        const std::size_t lo = index > kPeakRadius ? index - kPeakRadius : 0;
        const std::size_t hi = std::min(flux.size(), index + kPeakRadius + 1);
        if (flux[index] < *std::max_element(flux.begin() + static_cast<std::ptrdiff_t>(lo),
                                            flux.begin() + static_cast<std::ptrdiff_t>(hi))) {
            continue;
        }
        const double threshold = thresholdAt(flux, index, radius, scratch) + delta;
        if (flux[index] <= threshold) {
            continue;
        }
        const auto center = (static_cast<std::int64_t>(index) * static_cast<std::int64_t>(kHop));
        const std::int64_t frame = attackStart(mono, center - static_cast<std::int64_t>(kFrame / 2 + kHop),
                                               center + static_cast<std::int64_t>(kFrame / 2), sampleRate);
        if (!audible(mono, frame, sampleRate)) {
            continue;
        }
        Onset onset{.frame = frame,
                    .strength = flux[index],
                    .confidence = (flux[index] - threshold) / flux[index],
                    .pitchHz = std::nullopt,
                    .pitchConfidence = 0.0};
        if (!onsets.empty() && frame - onsets.back().frame < minGap) {
            if (onset.strength > onsets.back().strength) {
                onsets.back() = onset;
            }
            continue;
        }
        onsets.push_back(onset);
    }
    for (std::size_t index = 0; index < onsets.size(); ++index) {
        if (cancelled(options)) {
            return {};
        }
        const std::int64_t next =
            index + 1 < onsets.size() ? onsets[index + 1].frame : static_cast<std::int64_t>(mono.size());
        if (const auto pitch = pitchAfter(mono, onsets[index].frame, next, sampleRate)) {
            onsets[index].pitchConfidence = pitch->confidence;
            if (pitch->confidence >= kPitchedConfidence) {
                onsets[index].pitchHz = pitch->hz;
            }
        }
    }
    return onsets;
}

OnsetStrength onsetStrength(const Channels& channels, double sampleRate, double startSeconds) {
    SpectralFlux flux = spectralFlux(monoMix(channels), sampleRate, {});
    return {.values = std::move(flux.all),
            .lowValues = std::move(flux.low),
            .valuesPerSecond = sampleRate / static_cast<double>(kHop),
            .startSeconds = startSeconds};
}

StretchMode recommendMode(const std::vector<Onset>& onsets, double seconds) {
    if (onsets.empty()) {
        return StretchMode::poly;
    }
    const auto share = [&](double confidence) {
        return static_cast<double>(std::ranges::count_if(
                   onsets, [confidence](const Onset& onset) { return onset.pitchConfidence >= confidence; })) /
               static_cast<double>(onsets.size());
    };
    if (share(kPitchedConfidence) < 0.3 && static_cast<double>(onsets.size()) >= seconds) {
        return StretchMode::slice;
    }
    if (share(kOneVoiceConfidence) >= 0.7) {
        return StretchMode::mono;
    }
    return StretchMode::poly;
}

}  // namespace emerick::engine
