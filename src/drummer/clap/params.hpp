#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "emerick/drummer/device.hpp"

namespace emerick::drummer {

// Ids stay fixed across versions, since projects and automation name params by id. What a drummer plays is set per
// region, so the device keeps only the kit it plays the performance on.
enum class ParamId : std::uint8_t {
    DrumMap = 9,
    Channel = 10,
};

inline constexpr auto kParams = std::to_array<ParamId>({ParamId::DrumMap, ParamId::Channel});
inline constexpr std::size_t kParamCount = kParams.size();

struct ParamSpec {
    std::uint32_t id = 0;
    std::string name;
    double minimum = 0.0;
    double maximum = 1.0;
    double defaultValue = 0.0;
    bool choice = false;
};

// The spec of the param at index, from 0 to kParamCount.
ParamSpec paramSpecAt(std::size_t index);
// The index of the param with the id, or nullopt for an id no shown param has.
std::optional<std::size_t> paramIndex(std::uint32_t id);

using ParamValues = std::array<std::atomic<double>, kParamCount>;

void storeState(ParamValues& values, const DeviceState& state);
DeviceState stateOf(const ParamValues& values);

std::string paramText(std::size_t index, double value);
std::optional<double> paramFromText(std::size_t index, std::string_view text);

}  // namespace emerick::drummer
