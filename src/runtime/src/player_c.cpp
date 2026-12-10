#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <nlohmann/json.hpp>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "emerick/core/part_sync.hpp"
#include "emerick/engine/player.hpp"
#include "emerick/player.h"

struct EmerickPlayer {
    std::unique_ptr<emerick::engine::Player> player;
    std::vector<std::string> audio;
    std::string error;
};

namespace {

using emerick::engine::Player;

constexpr int kFailed = -1;

// No exception may leave a C call, so we turn each one that can happen into the message last_error returns. Only a
// failed allocation of that message escapes, and we treat it as fatal.
template <class Call>
// NOLINTNEXTLINE(bugprone-exception-escape)
int guarded(std::string& error, const Call& call) noexcept {
    try {
        error.clear();
        return call();
    } catch (const std::logic_error& failure) {
        error = failure.what();
    } catch (const std::runtime_error& failure) {
        error = failure.what();
    } catch (const nlohmann::json::exception& failure) {
        error = std::string("the manifest is not valid: ") + failure.what();
    } catch (const std::bad_alloc&) {
        error = "out of memory";
    }
    return kFailed;
}

template <class Call>
int guarded(EmerickPlayer* player, const Call& call) noexcept {
    return player == nullptr ? kFailed : guarded(player->error, call);
}

void checkSize(std::size_t frames, std::size_t channels) {
    if (frames > std::numeric_limits<std::size_t>::max() / channels) {
        throw std::invalid_argument("give fewer frames than fit in memory");
    }
}

const char* partId(const emerick::engine::SongPart* part) { return part == nullptr ? nullptr : part->id.c_str(); }

emerick::core::PartSync syncNamed(const char* name) {
    const std::string_view wanted = name == nullptr ? "" : name;
    // NOLINTNEXTLINE(readability-qualified-auto): the WebAssembly build wraps array iterators, which are not pointers.
    const auto found = std::ranges::find(emerick::core::kPartSyncs, wanted, &emerick::core::PartSyncName::id);
    if (found == emerick::core::kPartSyncs.end()) {
        throw std::invalid_argument("give when as now, beat, bar or end");
    }
    return found->sync;
}

}  // namespace

extern "C" {

EmerickPlayer* emerick_player_create(const char* manifest_json, char* error, size_t error_size) {
    std::unique_ptr<EmerickPlayer> made;
    std::string message;
    const int result = guarded(message, [&] {
        if (manifest_json == nullptr) {
            throw std::invalid_argument("give the manifest's text");
        }
        auto player = std::make_unique<Player>(emerick::engine::parseSong(manifest_json));
        std::vector<std::string> audio = emerick::engine::songAudioFiles(player->song());
        made = std::make_unique<EmerickPlayer>(
            EmerickPlayer{.player = std::move(player), .audio = std::move(audio), .error = {}});
        return 0;
    });
    if (result != 0 && error != nullptr && error_size > 0) {
        const std::size_t length = std::min(message.size(), error_size - 1);
        std::memcpy(error, message.data(), length);
        error[length] = '\0';
    }
    return result == 0 ? made.release() : nullptr;
}

void emerick_player_destroy(EmerickPlayer* player) { const std::unique_ptr<EmerickPlayer> owned(player); }

double emerick_player_sample_rate(const EmerickPlayer* player) {
    return player == nullptr ? 0.0 : player->player->song().sampleRate;
}

size_t emerick_player_audio_count(const EmerickPlayer* player) { return player == nullptr ? 0 : player->audio.size(); }

const char* emerick_player_audio_name(const EmerickPlayer* player, size_t index) {
    return player != nullptr && index < player->audio.size() ? player->audio[index].c_str() : nullptr;
}

int emerick_player_set_audio(EmerickPlayer* player, const char* name, const float* samples, size_t frames, int channels,
                             double sample_rate) {
    return guarded(player, [&] {
        if (name == nullptr || (samples == nullptr && frames > 0) || channels <= 0) {
            throw std::invalid_argument("give a name, the samples and a channel count above 0");
        }
        checkSize(frames, static_cast<std::size_t>(channels));
        const std::span<const float> source(samples, frames * static_cast<std::size_t>(channels));
        player->player->setAudio(
            name, {.samples = {source.begin(), source.end()}, .channels = channels, .sampleRate = sample_rate});
        return 0;
    });
}

int emerick_player_play(EmerickPlayer* player, const char* part) {
    return guarded(player, [&] {
        player->player->play(part == nullptr ? "" : part);
        return 0;
    });
}

int emerick_player_stop(EmerickPlayer* player) {
    return guarded(player, [&] {
        player->player->stop();
        return 0;
    });
}

int emerick_player_request(EmerickPlayer* player, const char* part, const char* when, const char* via) {
    return guarded(player, [&] {
        player->player->request(part == nullptr ? "" : part, syncNamed(when), via == nullptr ? "" : via);
        return 0;
    });
}

int emerick_player_event(EmerickPlayer* player, const char* event) {
    return guarded(player, [&] { return player->player->event(event == nullptr ? "" : event) ? 1 : 0; });
}

int emerick_player_set_param(EmerickPlayer* player, const char* param, double value) {
    return guarded(player, [&] {
        player->player->setParam(param == nullptr ? "" : param, value);
        return 0;
    });
}

void emerick_player_set_seed(EmerickPlayer* player, uint64_t seed) {
    guarded(player, [&] {
        player->player->setSeed(seed);
        return 0;
    });
}

int emerick_player_render(EmerickPlayer* player, float* out, size_t frames) {
    return guarded(player, [&] {
        if (out == nullptr && frames > 0) {
            throw std::invalid_argument("give a buffer for the frames");
        }
        checkSize(frames, 2);
        player->player->render(std::span(out, frames * 2));
        return 0;
    });
}

int emerick_player_playing(const EmerickPlayer* player) {
    return player != nullptr && player->player->playing() ? 1 : 0;
}

const char* emerick_player_playing_part(const EmerickPlayer* player) {
    return player == nullptr ? nullptr : partId(player->player->playingPart());
}

const char* emerick_player_queued_part(const EmerickPlayer* player) {
    return player == nullptr ? nullptr : partId(player->player->queuedPart());
}

int64_t emerick_player_position_ticks(const EmerickPlayer* player) {
    return player == nullptr ? 0 : player->player->positionTicks();
}

int64_t emerick_player_queued_at_ticks(const EmerickPlayer* player) {
    return player == nullptr ? -1 : player->player->queuedAtTicks().value_or(-1);
}

const char* emerick_player_last_error(const EmerickPlayer* player) {
    return player == nullptr ? nullptr : player->error.c_str();
}
}
