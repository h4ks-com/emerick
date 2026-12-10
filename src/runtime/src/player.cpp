#include "emerick/engine/player.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>

#include "clock.hpp"
#include "denormals.hpp"
#include "emerick/engine/audio_backend.hpp"
#include "emerick/engine/engine.hpp"
#include "emerick/engine/midi_backend.hpp"

namespace emerick::engine {

namespace {

constexpr const char* kDevice = "player";
constexpr std::size_t kChannels = 2;

}  // namespace

// Runs the engine's callback only when render asks, into channel buffers it sizes once when the stream opens.
class PlayerBackend final : public AudioBackend {
public:
    [[nodiscard]] std::vector<AudioDeviceInfo> devices() override {
        return {{.id = kDevice, .name = "Player", .inputChannels = 0, .outputChannels = static_cast<int>(kChannels)}};
    }

    StreamLayout open(const StreamRequest& request, AudioCallback callback) override {
        layout_ = concatenateDevices(devices(), request);
        callback_ = std::move(callback);
        for (std::vector<float>& channel : channels_) {
            channel.assign(static_cast<std::size_t>(layout_.maxFrames), 0.0F);
        }
        return layout_;
    }

    void close() override { callback_ = nullptr; }

    // Realtime once the stream is open: it neither allocates nor locks.
    void render(std::span<float> interleaved) {
        const FlushedDenormals flushed;
        const std::array<float*, kChannels> outputs{channels_[0].data(), channels_[1].data()};
        const auto frames = static_cast<Frames>(interleaved.size() / kChannels);
        std::ranges::fill(interleaved, 0.0F);
        for (Frames done = 0; done < frames && callback_;) {
            const Frames block = std::min(frames - done, layout_.maxFrames);
            callback_({block, framesToNs(processed_, layout_.sampleRate), {}, outputs});
            for (Frames frame = 0; frame < block; ++frame) {
                for (std::size_t channel = 0; channel < kChannels; ++channel) {
                    interleaved[(static_cast<std::size_t>(done + frame) * kChannels) + channel] =
                        channels_[channel][static_cast<std::size_t>(frame)];
                }
            }
            processed_ += block;
            done += block;
        }
    }

private:
    StreamLayout layout_;
    AudioCallback callback_;
    std::array<std::vector<float>, kChannels> channels_;
    Frames processed_ = 0;
};

Player::Player(Song song) : song_(std::move(song)) {
    auto files = std::make_unique<MemorySoundFiles>();
    files_ = files.get();
    auto backend = std::make_unique<PlayerBackend>();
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
    if (files_->holds(file)) {
        throw std::logic_error("the audio of " + file + " was already given; give each file once");
    }
    if (sound.sampleRate != song_.sampleRate) {
        throw std::invalid_argument("audio " + file + " is at " + std::to_string(sound.sampleRate) +
                                    " Hz and the song plays at " + std::to_string(song_.sampleRate) + " Hz");
    }
    files_->add(file, std::move(sound));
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
    for (const auto& [id, value] : params_) {
        engine_->setGameParam(id, value);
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
    std::vector<float> settle(static_cast<std::size_t>(kSettleBlocks * kBlockFrames) * kChannels);
    backend_->render(settle);
    engine_->play();
}

void Player::stop() {
    if (built_) {
        engine_->stop();
    }
}

void Player::request(std::string_view part, PartSync sync, std::string_view via) {
    const SongPart* found = findSongPart(song_, part);
    if (found == nullptr) {
        throw std::invalid_argument("the song has no part " + std::string(part));
    }
    const SongPart* viaPart = via.empty() ? nullptr : findSongPart(song_, via);
    if (!via.empty() && viaPart == nullptr) {
        throw std::invalid_argument("the song has no part " + std::string(via));
    }
    if (!playing()) {
        play(part);
        return;
    }
    PartChange change = songPartChange(*found, sync);
    if (viaPart != nullptr) {
        change.via = viaPart->range;
    }
    engine_->changePart(change);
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
    if (!std::isfinite(value)) {
        throw std::invalid_argument("give game parameter " + std::string(idOrName) + " a finite value");
    }
    const auto clamped = static_cast<float>(std::clamp(value, param->minimum, param->maximum));
    params_.insert_or_assign(param->id, clamped);
    if (built_) {
        engine_->setGameParam(param->id, clamped);
    }
}

void Player::setSeed(std::uint64_t seed) { engine_->setFollowSeed(seed); }

void Player::render(std::span<float> out) {
    if (built_) {
        backend_->render(out);
    } else {
        std::ranges::fill(out, 0.0F);
    }
}

bool Player::playing() const { return built_ && engine_->playing(); }

Ticks Player::positionTicks() const { return playing() ? engine_->position().ticks : 0; }

std::optional<Ticks> Player::queuedAtTicks() const { return built_ ? engine_->pendingPartChange() : std::nullopt; }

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
