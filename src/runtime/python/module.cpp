#include <nanobind/nanobind.h>
#include <nanobind/ndarray.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "emerick/player.h"

namespace nb = nanobind;
using namespace nb::literals;

namespace {

constexpr std::size_t kErrorSize = 512;

using Samples = nb::ndarray<const float, nb::shape<-1, -1>, nb::c_contig, nb::device::cpu>;
using Stereo = nb::ndarray<nb::numpy, float, nb::shape<-1, 2>>;

struct Destroy {
    void operator()(EmerickPlayer* player) const { emerick_player_destroy(player); }
};

class Player {
public:
    explicit Player(const std::string& manifest) {
        std::array<char, kErrorSize> error{};
        player_.reset(emerick_player_create(manifest.c_str(), error.data(), error.size()));
        if (!player_) {
            throw std::runtime_error(error.data());
        }
    }

    [[nodiscard]] double sampleRate() const { return emerick_player_sample_rate(player_.get()); }

    [[nodiscard]] std::vector<std::string> audioNames() const {
        std::vector<std::string> names;
        for (std::size_t index = 0; index < emerick_player_audio_count(player_.get()); ++index) {
            names.emplace_back(emerick_player_audio_name(player_.get(), index));
        }
        return names;
    }

    void setAudio(const std::string& name, const Samples& samples, double sampleRate) {
        check(emerick_player_set_audio(player_.get(), name.c_str(), samples.data(), samples.shape(0),
                                       static_cast<int>(samples.shape(1)), sampleRate));
    }

    void play(const std::string& part) { check(emerick_player_play(player_.get(), part.c_str())); }
    void stop() { check(emerick_player_stop(player_.get())); }
    bool event(const std::string& name) { return check(emerick_player_event(player_.get(), name.c_str())) == 1; }
    void setParam(const std::string& name, double value) {
        check(emerick_player_set_param(player_.get(), name.c_str(), value));
    }
    void seed(std::uint64_t value) { emerick_player_set_seed(player_.get(), value); }

    Stereo render(std::size_t frames) {
        auto* data = new float[frames * 2];
        const nb::capsule owner(data, [](void* pointer) noexcept { delete[] static_cast<float*>(pointer); });
        int result = 0;
        {
            const nb::gil_scoped_release released;
            result = emerick_player_render(player_.get(), data, frames);
        }
        check(result);
        return {data, {frames, 2}, owner};
    }

    [[nodiscard]] bool playing() const { return emerick_player_playing(player_.get()) == 1; }
    [[nodiscard]] std::optional<std::string> playingPart() const {
        return text(emerick_player_playing_part(player_.get()));
    }
    [[nodiscard]] std::optional<std::string> queuedPart() const {
        return text(emerick_player_queued_part(player_.get()));
    }

private:
    int check(int result) {
        if (result == -1) {
            throw std::runtime_error(emerick_player_last_error(player_.get()));
        }
        return result;
    }

    static std::optional<std::string> text(const char* value) {
        return value == nullptr ? std::nullopt : std::optional<std::string>(value);
    }

    std::unique_ptr<EmerickPlayer, Destroy> player_;
};

}  // namespace

NB_MODULE(emerick_runtime, module) {
    module.doc() = "Plays the dynamic songs that Emerick exports.";
    nb::class_<Player>(module, "Player")
        .def(nb::init<const std::string&>(), "manifest"_a)
        .def_prop_ro("sample_rate", &Player::sampleRate)
        .def_prop_ro("audio_names", &Player::audioNames)
        .def("set_audio", &Player::setAudio, "name"_a, "samples"_a, "sample_rate"_a)
        .def("play", &Player::play, "part"_a)
        .def("stop", &Player::stop)
        .def("event", &Player::event, "name"_a)
        .def("set_param", &Player::setParam, "name"_a, "value"_a)
        .def("seed", &Player::seed, "value"_a)
        .def("render", &Player::render, "frames"_a)
        .def_prop_ro("playing", &Player::playing)
        .def_prop_ro("playing_part", &Player::playingPart)
        .def_prop_ro("queued_part", &Player::queuedPart);
}
