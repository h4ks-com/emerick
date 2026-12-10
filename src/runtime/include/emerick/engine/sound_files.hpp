#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "emerick/core/time.hpp"

namespace emerick::engine {

using core::Frames;

// An audio file open for reading, frame after frame from where the last seek left it.
class SoundReader {
public:
    SoundReader() = default;
    SoundReader(const SoundReader&) = delete;
    SoundReader& operator=(const SoundReader&) = delete;
    SoundReader(SoundReader&&) = delete;
    SoundReader& operator=(SoundReader&&) = delete;
    virtual ~SoundReader() = default;

    [[nodiscard]] virtual int channels() const = 0;
    [[nodiscard]] virtual double sampleRate() const = 0;
    [[nodiscard]] virtual Frames frames() const = 0;
    virtual bool seek(Frames frame) = 0;
    // Reads interleaved frames into samples, which holds a whole number of frames, and returns how many it read.
    virtual Frames read(std::span<float> samples) = 0;
};

// An audio file open for writing interleaved frames.
class SoundWriter {
public:
    SoundWriter() = default;
    SoundWriter(const SoundWriter&) = delete;
    SoundWriter& operator=(const SoundWriter&) = delete;
    SoundWriter(SoundWriter&&) = delete;
    SoundWriter& operator=(SoundWriter&&) = delete;
    virtual ~SoundWriter() = default;

    // Returns false when the file could not take them.
    virtual bool write(std::span<const float> samples) = 0;
};

// Where the engine reads audio clips and metronome samples, and writes audio takes. The app reads and writes files on
// disk; a game hands the runtime its audio already decoded.
class SoundFiles {
public:
    SoundFiles() = default;
    SoundFiles(const SoundFiles&) = delete;
    SoundFiles& operator=(const SoundFiles&) = delete;
    SoundFiles(SoundFiles&&) = delete;
    SoundFiles& operator=(SoundFiles&&) = delete;
    virtual ~SoundFiles() = default;

    // Returns the reason when the file cannot be read.
    virtual std::expected<std::unique_ptr<SoundReader>, std::string> open(const std::filesystem::path& path) = 0;
    // Creates a float WAV, or returns the reason it cannot.
    virtual std::expected<std::unique_ptr<SoundWriter>, std::string> create(const std::filesystem::path& path,
                                                                            int channels, double sampleRate) = 0;
};

struct DecodedSound {
    std::vector<float> samples;  // interleaved
    int channels = 0;
    double sampleRate = 0.0;
};

// Sounds decoded by the caller, by the path a session names them by. It takes no recordings.
class MemorySoundFiles final : public SoundFiles {
public:
    MemorySoundFiles() = default;

    // Replaces any sound already at path.
    void add(const std::filesystem::path& path, DecodedSound sound);
    [[nodiscard]] bool holds(const std::filesystem::path& path) const;

    std::expected<std::unique_ptr<SoundReader>, std::string> open(const std::filesystem::path& path) override;
    std::expected<std::unique_ptr<SoundWriter>, std::string> create(const std::filesystem::path& path, int channels,
                                                                    double sampleRate) override;

private:
    // Each reader shares the sound it reads, so replacing a sound leaves a reader that plays it whole.
    std::map<std::filesystem::path, std::shared_ptr<const DecodedSound>> sounds_;
};

}  // namespace emerick::engine
