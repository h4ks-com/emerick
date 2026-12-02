#include "params.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "emerick/drummer/device.hpp"

namespace emerick::drummer {

namespace {

constexpr double kMaxChannel = 16.0;

std::size_t choice(double value) { return static_cast<std::size_t>(std::max(0L, std::lround(value))); }

double valueOf(const DeviceState& state, std::size_t index) {
    switch (kParams.at(index)) {
        case ParamId::DrumMap:
            return static_cast<double>(state.drumMap);
        case ParamId::Channel:
            return state.channel;
    }
    return 0.0;
}

void apply(DeviceState& state, std::size_t index, double value) {
    switch (kParams.at(index)) {
        case ParamId::DrumMap:
            state.drumMap = static_cast<DrumMapPreset>(std::min(choice(value), kDrumMapNames.size() - 1));
            return;
        case ParamId::Channel:
            state.channel = static_cast<int>(choice(value));
            return;
    }
}

}  // namespace

ParamSpec paramSpecAt(std::size_t index) {
    const ParamId id = kParams.at(index);
    const double defaultValue = valueOf(DeviceState{}, index);
    switch (id) {
        case ParamId::DrumMap:
            return {.id = static_cast<std::uint32_t>(id),
                    .name = "Drum map",
                    .minimum = 0.0,
                    .maximum = static_cast<double>(kDrumMapNames.size() - 1),
                    .defaultValue = defaultValue,
                    .choice = true};
        case ParamId::Channel:
            return {.id = static_cast<std::uint32_t>(id),
                    .name = "Channel",
                    .minimum = 1.0,
                    .maximum = kMaxChannel,
                    .defaultValue = defaultValue,
                    .choice = false};
    }
    return {};
}

std::optional<std::size_t> paramIndex(std::uint32_t id) {
    const auto* const found =
        std::ranges::find(kParams, id, [](ParamId param) { return static_cast<std::uint32_t>(param); });
    return found == kParams.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - kParams.begin())};
}

void storeState(ParamValues& values, const DeviceState& state) {
    for (std::size_t index = 0; index < kParamCount; ++index) {
        values.at(index).store(valueOf(state, index), std::memory_order_relaxed);
    }
}

DeviceState stateOf(const ParamValues& values) {
    DeviceState state;
    for (std::size_t index = 0; index < kParamCount; ++index) {
        const ParamSpec spec = paramSpecAt(index);
        apply(state, index, std::clamp(values.at(index).load(std::memory_order_relaxed), spec.minimum, spec.maximum));
    }
    return state;
}

std::string paramText(std::size_t index, double value) {
    switch (kParams.at(index)) {
        case ParamId::DrumMap:
            return std::string{kDrumMapNames.at(std::min(choice(value), kDrumMapNames.size() - 1))};
        case ParamId::Channel:
            return std::to_string(choice(value));
    }
    return {};
}

std::optional<double> paramFromText(std::size_t index, std::string_view text) {
    const ParamSpec spec = paramSpecAt(index);
    for (auto step = static_cast<long>(spec.minimum); step <= static_cast<long>(spec.maximum); ++step) {
        if (paramText(index, static_cast<double>(step)) == text) {
            return static_cast<double>(step);
        }
    }
    long value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return static_cast<double>(value);
}

}  // namespace emerick::drummer
