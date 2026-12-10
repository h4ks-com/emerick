#include <nanobind/nanobind.h>
#include <nanobind/ndarray.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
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

// The C API takes one thread at a time and render runs without the GIL, so every method takes the mutex. Only render
// holds it without the GIL, and it never waits for the GIL while it does, so the two locks cannot deadlock.
class Player {
public:
    explicit Player(const std::string& manifest) {
        std::array<char, kErrorSize> error{};
        player_.reset(emerick_player_create(manifest.c_str(), error.data(), error.size()));
        if (!player_) {
            throw std::runtime_error(error.data());
        }
    }

    [[nodiscard]] double sampleRate() const {
        const std::scoped_lock lock(mutex_);
        return emerick_player_sample_rate(player_.get());
    }

    [[nodiscard]] std::vector<std::string> audioNames() const {
        const std::scoped_lock lock(mutex_);
        std::vector<std::string> names;
        for (std::size_t index = 0; index < emerick_player_audio_count(player_.get()); ++index) {
            names.emplace_back(emerick_player_audio_name(player_.get(), index));
        }
        return names;
    }

    void setAudio(const std::string& name, const Samples& samples, double sampleRate) {
        const std::scoped_lock lock(mutex_);
        check(emerick_player_set_audio(player_.get(), name.c_str(), samples.data(), samples.shape(0),
                                       static_cast<int>(samples.shape(1)), sampleRate));
    }

    void play(const std::string& part) {
        const std::scoped_lock lock(mutex_);
        check(emerick_player_play(player_.get(), part.c_str()));
    }

    void stop() {
        const std::scoped_lock lock(mutex_);
        check(emerick_player_stop(player_.get()));
    }

    void request(const std::string& part, const std::string& when, const std::optional<std::string>& via) {
        const std::scoped_lock lock(mutex_);
        check(emerick_player_request(player_.get(), part.c_str(), when.c_str(), via ? via->c_str() : nullptr));
    }

    bool event(const std::string& name) {
        const std::scoped_lock lock(mutex_);
        return check(emerick_player_event(player_.get(), name.c_str())) == 1;
    }

    void setParam(const std::string& name, double value) {
        const std::scoped_lock lock(mutex_);
        check(emerick_player_set_param(player_.get(), name.c_str(), value));
    }

    void seed(std::uint64_t value) {
        const std::scoped_lock lock(mutex_);
        emerick_player_set_seed(player_.get(), value);
    }

    Stereo render(std::size_t frames) {
        auto samples = std::make_unique<float[]>(frames * 2);
        float* data = samples.get();
        const nb::capsule owner(data, [](void* pointer) noexcept {
            const std::unique_ptr<float[]> released(static_cast<float*>(pointer));
        });
        static_cast<void>(samples.release());
        std::string error;
        {
            const nb::gil_scoped_release released;
            const std::scoped_lock lock(mutex_);
            if (emerick_player_render(player_.get(), data, frames) == -1) {
                error = emerick_player_last_error(player_.get());
            }
        }
        if (!error.empty()) {
            throw std::runtime_error(error);
        }
        return {data, {frames, 2}, owner};
    }

    [[nodiscard]] bool playing() const {
        const std::scoped_lock lock(mutex_);
        return emerick_player_playing(player_.get()) == 1;
    }

    [[nodiscard]] std::optional<std::string> playingPart() const {
        const std::scoped_lock lock(mutex_);
        return text(emerick_player_playing_part(player_.get()));
    }

    [[nodiscard]] std::optional<std::string> queuedPart() const {
        const std::scoped_lock lock(mutex_);
        return text(emerick_player_queued_part(player_.get()));
    }

    [[nodiscard]] std::int64_t positionTicks() const {
        const std::scoped_lock lock(mutex_);
        return emerick_player_position_ticks(player_.get());
    }

    [[nodiscard]] std::optional<std::int64_t> queuedAtTicks() const {
        const std::scoped_lock lock(mutex_);
        const std::int64_t at = emerick_player_queued_at_ticks(player_.get());
        return at < 0 ? std::nullopt : std::optional<std::int64_t>(at);
    }

private:
    int check(int result) const {
        if (result == -1) {
            throw std::runtime_error(emerick_player_last_error(player_.get()));
        }
        return result;
    }

    static std::optional<std::string> text(const char* value) {
        return value == nullptr ? std::nullopt : std::optional<std::string>(value);
    }

    mutable std::mutex mutex_;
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
        .def("request", &Player::request, "part"_a, "when"_a = "bar", "via"_a = nb::none())
        .def("event", &Player::event, "name"_a)
        .def("set_param", &Player::setParam, "name"_a, "value"_a)
        .def("seed", &Player::seed, "value"_a)
        .def("render", &Player::render, "frames"_a)
        .def_prop_ro("playing", &Player::playing)
        .def_prop_ro("playing_part", &Player::playingPart)
        .def_prop_ro("queued_part", &Player::queuedPart)
        .def_prop_ro("position_ticks", &Player::positionTicks)
        .def_prop_ro("queued_at_ticks", &Player::queuedAtTicks);
}
