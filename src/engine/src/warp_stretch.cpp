#include "warp_stretch.hpp"

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <ranges>
#include <span>
#include <vector>

namespace emerick::engine {

namespace {

using core::sourceAt;
using core::WarpPoint;

constexpr std::size_t kBlock = 8192;
// The stretcher moves on to the next key frame's ratio only at the start of a process call, so short calls keep each
// point within one analysis hop of where it was asked to land.
constexpr std::size_t kProcessBlock = 64;

RubberBand::RubberBandStretcher::Options stretchOptions(bool oneVoice) {
    using Stretcher = RubberBand::RubberBandStretcher;
    Stretcher::Options options =
        Stretcher::OptionProcessOffline | Stretcher::OptionEngineFiner | Stretcher::OptionThreadingNever;
    if (oneVoice) {
        options |= Stretcher::OptionFormantPreserved | Stretcher::OptionChannelsTogether;
    }
    return options;
}

// The source the output reads, from the frame that plays at its start to the one that plays at its end, with silence
// where that runs past the input.
Channels sourceSpan(const Channels& input, std::int64_t first, std::size_t length) {
    return input | std::views::transform([&](const std::vector<float>& channel) {
               std::vector<float> span(length, 0.0F);
               const auto size = static_cast<std::int64_t>(channel.size());
               const std::int64_t from = std::clamp<std::int64_t>(first, 0, size);
               const std::int64_t to = std::clamp<std::int64_t>(first + static_cast<std::int64_t>(length), 0, size);
               std::copy(channel.begin() + from, channel.begin() + to, span.begin() + (from - first));
               return span;
           }) |
           std::ranges::to<std::vector>();
}

std::vector<const float*> blockPointers(const Channels& channels, std::size_t from) {
    return channels |
           std::views::transform([from](const std::vector<float>& channel) { return channel.data() + from; }) |
           std::ranges::to<std::vector>();
}

}  // namespace

Channels stretchWarped(const Channels& input, std::span<const WarpPoint> points, std::size_t frames, bool oneVoice,
                       double sampleRate, const std::atomic<bool>& cancel) {
    Channels output(input.size(), std::vector<float>(frames, 0.0F));
    const auto first = static_cast<std::int64_t>(std::floor(sourceAt(points, 0.0)));
    const auto last = static_cast<std::int64_t>(std::ceil(sourceAt(points, static_cast<double>(frames))));
    if (input.empty() || frames == 0 || last <= first) {
        return output;
    }
    const auto length = static_cast<std::size_t>(last - first);
    const Channels source = sourceSpan(input, first, length);

    RubberBand::RubberBandStretcher stretcher(static_cast<std::size_t>(sampleRate), input.size(),
                                              stretchOptions(oneVoice),
                                              static_cast<double>(frames) / static_cast<double>(length));
    stretcher.setMaxProcessSize(kBlock);
    stretcher.setExpectedInputDuration(length);
    for (std::size_t from = 0; from < length; from += kBlock) {
        const std::size_t count = std::min(kBlock, length - from);
        stretcher.study(blockPointers(source, from).data(), count, from + count == length);
    }
    std::map<std::size_t, std::size_t> keyFrames;
    for (const WarpPoint& point : points) {
        const double at = point.source - static_cast<double>(first);
        if (at > 0 && at < static_cast<double>(length) && point.target > 0 &&
            point.target < static_cast<double>(frames)) {
            keyFrames.insert_or_assign(static_cast<std::size_t>(std::lround(at)),
                                       static_cast<std::size_t>(std::lround(point.target)));
        }
    }
    stretcher.setKeyFrameMap(keyFrames);

    std::size_t written = 0;
    std::vector<std::vector<float>> block(input.size(), std::vector<float>(kBlock));
    std::vector<float*> blockOut = block |
                                   std::views::transform([](std::vector<float>& channel) { return channel.data(); }) |
                                   std::ranges::to<std::vector>();
    const auto drain = [&] {
        for (int available = stretcher.available(); available > 0 && written < frames;
             available = stretcher.available()) {
            const std::size_t got =
                stretcher.retrieve(blockOut.data(), std::min(static_cast<std::size_t>(available), kBlock));
            const std::size_t kept = std::min(got, frames - written);
            for (std::size_t channel = 0; channel < input.size(); ++channel) {
                std::copy_n(block[channel].begin(), kept,
                            output[channel].begin() + static_cast<std::ptrdiff_t>(written));
            }
            written += kept;
        }
    };
    for (std::size_t from = 0; from < length && !cancel; from += kProcessBlock) {
        const std::size_t count = std::min(kProcessBlock, length - from);
        stretcher.process(blockPointers(source, from).data(), count, from + count == length);
        drain();
    }
    drain();
    return output;
}

}  // namespace emerick::engine
