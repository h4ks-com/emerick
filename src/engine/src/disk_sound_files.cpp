#include "emerick/engine/disk_sound_files.hpp"

#include <sndfile.h>

#include <algorithm>
#include <utility>

#include "emerick/engine/sound_file.hpp"

namespace emerick::engine {

namespace {

class DiskReader final : public SoundReader {
public:
    DiskReader(SndFile file, const SF_INFO& info) : file_(std::move(file)), info_(info) {}

    [[nodiscard]] int channels() const override { return info_.channels; }
    [[nodiscard]] double sampleRate() const override { return info_.samplerate; }
    [[nodiscard]] Frames frames() const override { return info_.frames; }
    bool seek(Frames frame) override { return sf_seek(file_.get(), frame, SEEK_SET) >= 0; }
    Frames read(std::span<float> samples) override {
        const auto wanted = static_cast<sf_count_t>(samples.size() / static_cast<std::size_t>(info_.channels));
        return std::max<sf_count_t>(sf_readf_float(file_.get(), samples.data(), wanted), 0);
    }

private:
    SndFile file_;
    SF_INFO info_;
};

class DiskWriter final : public SoundWriter {
public:
    DiskWriter(SndFile file, int channels) : file_(std::move(file)), channels_(channels) {}

    bool write(std::span<const float> samples) override {
        const auto frames = static_cast<sf_count_t>(samples.size() / static_cast<std::size_t>(channels_));
        return sf_writef_float(file_.get(), samples.data(), frames) == frames;
    }

private:
    SndFile file_;
    int channels_;
};

}  // namespace

std::expected<std::unique_ptr<SoundReader>, std::string> DiskSoundFiles::open(const std::filesystem::path& path) {
    SF_INFO info{};
    SndFile file{openSoundFile(path, SFM_READ, &info)};
    if (!file) {
        return std::unexpected(std::string{sf_strerror(nullptr)});
    }
    return std::make_unique<DiskReader>(std::move(file), info);
}

std::expected<std::unique_ptr<SoundWriter>, std::string> DiskSoundFiles::create(const std::filesystem::path& path,
                                                                                int channels, double sampleRate) {
    SF_INFO info{};
    info.samplerate = static_cast<int>(sampleRate);
    info.channels = channels;
    info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
    SndFile file{openSoundFile(path, SFM_WRITE, &info)};
    if (!file) {
        return std::unexpected(std::string{sf_strerror(nullptr)});
    }
    return std::make_unique<DiskWriter>(std::move(file), channels);
}

}  // namespace emerick::engine
