// The Drummer device: a CLAP note effect that plays the drummer performance its track sends, as General MIDI drum
// notes, on the kit and channel its params choose, for the instrument that takes its output. The host renders the
// performance from the track's regions, so the device keeps no regions of its own. Params change on either thread;
// each note reads them once.

#include <clap/clap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "emerick/clap_support/device.hpp"
#include "emerick/core/midi.hpp"
#include "emerick/drummer/device.hpp"
#include "params.hpp"

namespace {

namespace drummer = emerick::drummer;
namespace support = emerick::clap_support;
using support::eventAs;

constexpr std::uint8_t kStatusMask = 0xF0;

struct Plugin {
    clap_plugin plugin{};
    const clap_host* host = nullptr;
    drummer::ParamValues values{};
};

Plugin& pluginOf(const clap_plugin* plugin) { return *static_cast<Plugin*>(plugin->plugin_data); }

drummer::DeviceState stateOf(const Plugin& plugin) { return drummer::stateOf(plugin.values); }

void setParam(Plugin& plugin, const clap_event_header* header) {
    const auto& change = eventAs<clap_event_param_value>(header);
    if (const std::optional<std::size_t> index = drummer::paramIndex(change.param_id)) {
        plugin.values.at(*index).store(change.value, std::memory_order_relaxed);
    }
}

// Sends a performance note on the kit and channel the params choose, and every other message as it came.
void play(Plugin& plugin, const clap_event_header* header, const clap_output_events* out) {
    clap_event_midi event = eventAs<clap_event_midi>(header);
    const auto type = static_cast<std::uint8_t>(event.data[0] & kStatusMask);
    if (type == emerick::core::midi::kNoteOn || type == emerick::core::midi::kNoteOff) {
        const drummer::DeviceState state = stateOf(plugin);
        const std::optional<std::uint8_t> note = drummer::mappedNote(state, event.data[1]);
        if (!note) {
            return;
        }
        event.data[0] = emerick::core::midi::statusFor(type, state.channel);
        event.data[1] = *note;
    }
    event.port_index = 0;
    out->try_push(out, &event.header);
}

clap_process_status process(const clap_plugin* clapPlugin, const clap_process* process) {
    Plugin& plugin = pluginOf(clapPlugin);
    const std::uint32_t count = process->in_events->size(process->in_events);
    for (std::uint32_t index = 0; index < count; ++index) {
        const clap_event_header* header = process->in_events->get(process->in_events, index);
        if (header->space_id != CLAP_CORE_EVENT_SPACE_ID) {
            continue;
        }
        if (header->type == CLAP_EVENT_PARAM_VALUE) {
            setParam(plugin, header);
        } else if (header->type == CLAP_EVENT_MIDI) {
            play(plugin, header, process->out_events);
        }
    }
    return CLAP_PROCESS_CONTINUE;
}

std::uint32_t notePortCount(const clap_plugin* /*unused*/, bool /*unused*/) { return 1; }

bool notePortGet(const clap_plugin* /*unused*/, std::uint32_t index, bool isInput, clap_note_port_info* info) {
    return support::notePort(index, isInput, info, "Performance", "Drums");
}

const clap_plugin_note_ports kNotePorts{notePortCount, notePortGet};

bool saveState(const clap_plugin* clapPlugin, const clap_ostream* stream) {
    return support::writeAll(stream, drummer::saveDeviceState(stateOf(pluginOf(clapPlugin))));
}

bool loadState(const clap_plugin* clapPlugin, const clap_istream* stream) {
    const std::optional<std::string> text = support::readAll(stream);
    const auto state = text ? drummer::parseDeviceState(*text) : std::nullopt;
    if (!state) {
        return false;
    }
    drummer::storeState(pluginOf(clapPlugin).values, *state);
    return true;
}

const clap_plugin_state kState{saveState, loadState};

bool paramInfo(const clap_plugin* /*unused*/, std::uint32_t index, clap_param_info* info) {
    if (index >= drummer::kParamCount) {
        return false;
    }
    const drummer::ParamSpec spec = drummer::paramSpecAt(index);
    *info = {};
    info->id = spec.id;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED;
    if (spec.choice) {
        info->flags |= CLAP_PARAM_IS_ENUM;
    }
    std::ranges::copy(std::string_view{spec.name}.substr(0, std::size(info->name) - 1), std::begin(info->name));
    info->min_value = spec.minimum;
    info->max_value = spec.maximum;
    info->default_value = spec.defaultValue;
    return true;
}

bool paramValue(const clap_plugin* clapPlugin, clap_id id, double* value) {
    const std::optional<std::size_t> index = drummer::paramIndex(id);
    if (!index) {
        return false;
    }
    *value = pluginOf(clapPlugin).values.at(*index).load(std::memory_order_relaxed);
    return true;
}

bool paramText(const clap_plugin* /*unused*/, clap_id id, double value, char* text, std::uint32_t size) {
    const std::optional<std::size_t> index = drummer::paramIndex(id);
    if (!index || size == 0) {
        return false;
    }
    const std::string label = drummer::paramText(*index, value);
    const std::span<char> out(text, size);
    const std::size_t length = std::min<std::size_t>(label.size(), size - 1);
    std::ranges::copy(std::string_view{label}.substr(0, length), out.begin());
    out[length] = '\0';
    return true;
}

bool paramFromText(const clap_plugin* /*unused*/, clap_id id, const char* text, double* value) {
    const std::optional<std::size_t> index = drummer::paramIndex(id);
    const auto parsed = index ? drummer::paramFromText(*index, text) : std::nullopt;
    if (!parsed) {
        return false;
    }
    *value = *parsed;
    return true;
}

void paramFlush(const clap_plugin* clapPlugin, const clap_input_events* in, const clap_output_events* /*unused*/) {
    const std::uint32_t count = in->size(in);
    for (std::uint32_t index = 0; index < count; ++index) {
        const clap_event_header* header = in->get(in, index);
        if (header->space_id == CLAP_CORE_EVENT_SPACE_ID && header->type == CLAP_EVENT_PARAM_VALUE) {
            setParam(pluginOf(clapPlugin), header);
        }
    }
}

const clap_plugin_params kParams{
    [](const clap_plugin*) -> std::uint32_t { return static_cast<std::uint32_t>(drummer::kParamCount); },
    paramInfo,
    paramValue,
    paramText,
    paramFromText,
    paramFlush};

const void* extension(const clap_plugin* /*unused*/, const char* id) {
    if (std::strcmp(id, std::data(CLAP_EXT_AUDIO_PORTS)) == 0) {
        return &support::kNoAudioPorts;
    }
    if (std::strcmp(id, std::data(CLAP_EXT_NOTE_PORTS)) == 0) {
        return &kNotePorts;
    }
    if (std::strcmp(id, std::data(CLAP_EXT_STATE)) == 0) {
        return &kState;
    }
    if (std::strcmp(id, std::data(CLAP_EXT_PARAMS)) == 0) {
        return &kParams;
    }
    return nullptr;
}

constexpr std::array<const char*, 2> kFeatures{CLAP_PLUGIN_FEATURE_NOTE_EFFECT, nullptr};

const clap_plugin_descriptor kDescriptor{CLAP_VERSION_INIT,
                                         drummer::kDrummerPluginId,
                                         "Drummer",
                                         "Emerick",
                                         "",
                                         "",
                                         "",
                                         "1.0.0",
                                         "Plays its track's drummer regions on a drum kit for the instrument after it",
                                         kFeatures.data()};

bool init(const clap_plugin* clapPlugin) {
    drummer::storeState(pluginOf(clapPlugin).values, {});
    return true;
}

const clap_plugin* createPlugin(const clap_plugin_factory* /*unused*/, const clap_host* host, const char* id) {
    if (std::string_view{id} != drummer::kDrummerPluginId) {
        return nullptr;
    }
    auto plugin = std::make_unique<Plugin>();
    plugin->host = host;
    plugin->plugin = {&kDescriptor,
                      plugin.get(),
                      init,
                      [](const clap_plugin* clapPlugin) { std::unique_ptr<Plugin>{&pluginOf(clapPlugin)}.reset(); },
                      [](const clap_plugin*, double, std::uint32_t, std::uint32_t) { return true; },
                      [](const clap_plugin*) {},
                      [](const clap_plugin*) { return true; },
                      [](const clap_plugin*) {},
                      [](const clap_plugin*) {},
                      process,
                      extension,
                      [](const clap_plugin*) {}};
    return &plugin.release()->plugin;
}

const clap_plugin_factory kFactory{
    [](const clap_plugin_factory*) -> std::uint32_t { return 1; },
    [](const clap_plugin_factory*, std::uint32_t index) { return index == 0 ? &kDescriptor : nullptr; }, createPlugin};

const void* factory(const char* id) {
    return std::strcmp(id, std::data(CLAP_PLUGIN_FACTORY_ID)) == 0 ? &kFactory : nullptr;
}

}  // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry{CLAP_VERSION_INIT, [](const char*) { return true; }, [] {},
                                                          factory};
