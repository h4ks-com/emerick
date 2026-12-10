#include "emerick/engine/player.hpp"

#include <algorithm>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>

#include "emerick/engine/audio_backend.hpp"
#include "emerick/engine/engine.hpp"
#include "emerick/engine/midi_backend.hpp"

namespace emerick::engine {

namespace {

constexpr const char* kDevice = "player";
// Faders and lanes ramp to the values at the part's start while stopped, as in the app's offline renders, so the part
// starts at its levels with no ramp heard.
constexpr Frames kSettleFrames = 16 * Player::kBlockFrames;

}  // namespace

Player::Player(Song song) : song_(std::move(song)) {
    auto files = std::make_unique<MemorySoundFiles>();
    files_ = files.get();
    auto backend = std::make_unique<OfflineBackend>(std::vector<AudioDeviceInfo>{{kDevice, "Player", 0, 2}});
    backend_ = backend.get();
    engine_ = std::make_unique<Engine>(
        std::move(backend),
        std::make_unique<VirtualMidiBackend>(std::vector<std::string>{}, std::vector<std::string>{}), std::move(files),
        Engine::Options{.sampleRate = song_.sampleRate,
                        .blockFrames = kBlockFrames,
                        .recordingDelay = 0,
                        .pipelineBuses = false,
                        .workerThreads = false});
}

Player::~Player() = default;

void Player::setAudio(const std::string& file, DecodedSound sound) {
    if (!std::ranges::contains(songAudioFiles(song_), file)) {
        throw std::invalid_argument("the song names no audio file " + file);
    }
    if (sound.sampleRate != song_.sampleRate) {
        throw std::invalid_argument("audio " + file + " is at " + std::to_string(sound.sampleRate) +
                                    " Hz and the song plays at " + std::to_string(song_.sampleRate) + " Hz");
    }
    files_->add(file, std::move(sound));
    built_ = false;
}

void Player::ensureSession() {
    if (built_) {
        return;
    }
    for (const std::string& file : songAudioFiles(song_)) {
        if (!files_->holds(file)) {
            throw std::logic_error("give the audio of " + file + " before playing");
        }
    }
    engine_->setSession(songSession(song_, kDevice));
    if (!engine_->sessionErrors().empty()) {
        const SessionError& error = engine_->sessionErrors().front();
        throw std::logic_error("track " + error.trackId + ": " + error.message);
    }
    engine_->keepWarm(true);
    built_ = true;
}

void Player::play(std::string_view part) {
    const SongPart* found = findSongPart(song_, part);
    if (found == nullptr) {
        throw std::invalid_argument("the song has no part " + std::string(part));
    }
    ensureSession();
    if (engine_->playing()) {
        engine_->stop();
    }
    engine_->changePart(songPartChange(*found, PartSync::now));
    backend_->process(kSettleFrames);
    backend_->takeOutputs();
    engine_->play();
}

void Player::stop() {
    if (built_) {
        engine_->stop();
    }
}

bool Player::event(std::string_view name) {
    if (!built_ || !engine_->playing()) {
        return false;
    }
    const auto change = songEventChange(song_, name, playingPart(), !engine_->pendingPartChange());
    if (change) {
        engine_->changePart(*change);
    }
    return change.has_value();
}

void Player::setParam(std::string_view idOrName, double value) {
    const SongParam* param = findSongParam(song_, idOrName);
    if (param == nullptr) {
        throw std::invalid_argument("the song has no game parameter " + std::string(idOrName));
    }
    engine_->setGameParam(param->id, static_cast<float>(std::clamp(value, param->minimum, param->maximum)));
}

void Player::setSeed(std::uint64_t seed) { engine_->setFollowSeed(seed); }

void Player::render(std::span<float> out) {
    std::ranges::fill(out, 0.0F);
    if (!built_) {
        return;
    }
    backend_->process(static_cast<Frames>(out.size() / 2));
    const std::vector<std::vector<float>> channels = backend_->takeOutputs();
    for (std::size_t channel = 0; channel < std::min<std::size_t>(channels.size(), 2); ++channel) {
        for (std::size_t frame = 0; frame < channels[channel].size() && frame < out.size() / 2; ++frame) {
            out[(frame * 2) + channel] = channels[channel][frame];
        }
    }
}

bool Player::playing() const { return built_ && engine_->playing(); }

const SongPart* Player::playingPart() const {
    return playing() ? songPartAt(song_, engine_->position().ticks) : nullptr;
}

const SongPart* Player::queuedPart() const {
    const std::optional<Ticks> target = built_ ? engine_->pendingPartTarget() : std::nullopt;
    if (!target) {
        return nullptr;
    }
    const auto found = std::ranges::find(song_.parts, *target, [](const SongPart& part) { return part.range.start; });
    return found == song_.parts.end() ? nullptr : &*found;
}

}  // namespace emerick::engine
