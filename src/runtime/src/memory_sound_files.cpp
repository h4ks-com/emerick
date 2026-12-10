#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>

#include "emerick/engine/sound_files.hpp"

namespace emerick::engine {

namespace {

class MemoryReader final : public SoundReader {
public:
    explicit MemoryReader(std::shared_ptr<const DecodedSound> sound) : sound_(std::move(sound)) {}

    [[nodiscard]] int channels() const override { return sound_->channels; }
    [[nodiscard]] double sampleRate() const override { return sound_->sampleRate; }
    [[nodiscard]] Frames frames() const override {
        return static_cast<Frames>(sound_->samples.size() / static_cast<std::size_t>(sound_->channels));
    }

    bool seek(Frames frame) override {
        if (frame < 0 || frame > frames()) {
            return false;
        }
        next_ = frame;
        return true;
    }

    Frames read(std::span<float> samples) override {
        const auto width = static_cast<std::size_t>(sound_->channels);
        const Frames count = std::min(static_cast<Frames>(samples.size() / width), frames() - next_);
        const auto first =
            sound_->samples.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(next_) * width);
        std::copy_n(first, static_cast<std::size_t>(count) * width, samples.begin());
        next_ += count;
        return count;
    }

private:
    std::shared_ptr<const DecodedSound> sound_;
    Frames next_ = 0;
};

}  // namespace

void MemorySoundFiles::add(const std::filesystem::path& path, DecodedSound sound) {
    if (sound.channels <= 0 || sound.sampleRate <= 0.0 ||
        sound.samples.size() % static_cast<std::size_t>(sound.channels) != 0) {
        throw std::invalid_argument("give " + path.generic_string() +
                                    " at least one channel, a sample rate and whole frames");
    }
    sounds_.insert_or_assign(path, std::make_shared<const DecodedSound>(std::move(sound)));
}

bool MemorySoundFiles::holds(const std::filesystem::path& path) const { return sounds_.contains(path); }

std::expected<std::unique_ptr<SoundReader>, std::string> MemorySoundFiles::open(const std::filesystem::path& path) {
    const auto found = sounds_.find(path);
    if (found == sounds_.end()) {
        return std::unexpected("no audio was given for " + path.generic_string());
    }
    return std::make_unique<MemoryReader>(found->second);
}

std::expected<std::unique_ptr<SoundWriter>, std::string> MemorySoundFiles::create(const std::filesystem::path& path,
                                                                                  int /*channels*/,
                                                                                  double /*sampleRate*/) {
    return std::unexpected("cannot record " + path.generic_string() + " here");
}

}  // namespace emerick::engine
