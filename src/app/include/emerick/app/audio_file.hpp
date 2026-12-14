#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "emerick/app/params.hpp"
#include "emerick/core/time.hpp"
#include "emerick/model/document.hpp"
#include "emerick/model/project.hpp"

namespace emerick::app {

struct AudioFileInfo {
    core::Frames frames = 0;
    int sampleRate = 0;
    int channels = 0;
};

std::optional<AudioFileInfo> readAudioInfo(const std::filesystem::path& path);

struct AudioData {
    std::vector<std::vector<float>> channels;
    double sampleRate = 0;
};

// Reads every channel of a WAV, AIFF or other file libsndfile opens. Throws AppError when it cannot.
AudioData readAudio(const std::filesystem::path& path);

// The path of the clip's file, which the project folder holds unless the clip names an absolute path.
std::filesystem::path audioClipPath(const model::AudioClip& clip, const std::filesystem::path& folder);

// The frames of each channel from offset on, silent where they run past either end of the audio.
std::vector<std::vector<float>> sourceSpan(const AudioData& audio, core::Frames offset, core::Frames frames);

struct TrackAudioClips {
    model::TrackId track;
    std::vector<const model::AudioClip*> clips;
};

// The audio clip the clip param names, or else the unmuted audio clips of the track the track param names. Throws
// AppError for a MIDI clip, pointing to midiAction, and when params name neither.
TrackAudioClips targetAudioClips(const model::Project& project, const Json& params, std::string_view midiAction);

struct AudioSection {
    AudioData audio;
    double from = 0;
    double to = 0;
};

// The part of the audio from the from param to the to param, in seconds and by default the whole. Throws AppError
// unless from comes before to.
AudioSection audioSection(const AudioData& audio, const Json& params);

enum class AudioFormat : std::uint8_t { Wav, Flac, Ogg, Opus, Mp3 };

// Each format by the name an export takes and the suffix of its files.
inline constexpr std::array<std::pair<std::string_view, AudioFormat>, 5> kAudioFormats{{{"wav", AudioFormat::Wav},
                                                                                        {"flac", AudioFormat::Flac},
                                                                                        {"ogg", AudioFormat::Ogg},
                                                                                        {"opus", AudioFormat::Opus},
                                                                                        {"mp3", AudioFormat::Mp3}}};

std::string_view audioFormatName(AudioFormat format);

// WAV holds 32-bit floats and FLAC 24-bit integers. Quality from 0 to 1 sets the lossy formats' variable bitrate.
struct AudioEncoding {
    AudioFormat format = AudioFormat::Wav;
    double quality = 0.6;
};

// The format named by format, else by the path's suffix, at quality or the default. Throws AppError listing the
// formats for an unknown one, and for a quality outside 0 to 1.
AudioEncoding audioEncoding(const std::filesystem::path& path, const std::optional<std::string>& format,
                            std::optional<double> quality);

// Writes one audio file chunk by chunk, with a channel per vector of each chunk. Throws AppError on failure, and
// before it creates the file when this libsndfile cannot encode the format at that rate.
class AudioWriter {
public:
    AudioWriter(const std::filesystem::path& path, std::size_t channels, double sampleRate,
                AudioEncoding encoding = {});
    ~AudioWriter();
    AudioWriter(AudioWriter&&) noexcept;
    AudioWriter& operator=(AudioWriter&&) noexcept;
    AudioWriter(const AudioWriter&) = delete;
    AudioWriter& operator=(const AudioWriter&) = delete;

    // Appends the chunk; every vector has the same length.
    void write(std::span<const std::vector<float>> channels);

private:
    struct File;
    std::unique_ptr<File> file_;
};

// Writes one float WAV with a channel per vector; every vector has the same length. Throws AppError on failure.
void writeWav(const std::filesystem::path& path, const std::vector<std::vector<float>>& channels, double sampleRate);
void writeAudio(const std::filesystem::path& path, const std::vector<std::vector<float>>& channels, double sampleRate,
                AudioEncoding encoding);

// Imports and recorded takes both end here: a file outside <folder>/audio is copied in under a free name, and the
// clip spans the whole file. Throws AppError for an unreadable or empty file or another sample rate.
model::AudioClip clipFromFile(const std::filesystem::path& source, const std::filesystem::path& folder,
                              core::Ticks start, const core::TempoMap& tempo, double sampleRate);

// The path in folder named as name's file, with a number added until no file takes it.
std::filesystem::path freePath(const std::filesystem::path& folder, const std::filesystem::path& name);

}  // namespace emerick::app
