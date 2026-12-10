#include "clip_stream.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace emerick::engine {

namespace {

constexpr Frames kReadChunkFrames = 4096;
constexpr double kReadAheadSeconds = 2.0;

}  // namespace

std::expected<std::unique_ptr<SoundReader>, std::string> openClipFile(SoundFiles& files,
                                                                      const std::filesystem::path& path,
                                                                      double sampleRate) {
    auto opened = files.open(path);
    if (!opened) {
        return std::unexpected("cannot open audio clip " + path.string() + ": " + opened.error());
    }
    if (const auto rate = static_cast<int>((*opened)->sampleRate()); rate != static_cast<int>(sampleRate)) {
        return std::unexpected("audio clip " + path.string() + " is at " + std::to_string(rate) +
                               " Hz and the stream runs at " + std::to_string(static_cast<int>(sampleRate)) + " Hz");
    }
    return opened;
}

std::optional<Preload> preloadClip(SoundFiles& files, const std::filesystem::path& path, double sampleRate,
                                   Frames sourceOffset, Frames local, Frames frames) {
    auto opened = openClipFile(files, path, sampleRate);
    if (!opened || !(*opened)->seek(sourceOffset + local)) {
        return std::nullopt;
    }
    SoundReader& reader = **opened;
    frames = std::clamp<Frames>(frames, 0, reader.frames() - sourceOffset - local);
    const auto channels = static_cast<std::size_t>(reader.channels());
    Preload preload{
        .start = local, .frames = 0, .samples = std::vector<float>(static_cast<std::size_t>(frames) * channels)};
    preload.frames = reader.read(preload.samples);
    preload.samples.resize(static_cast<std::size_t>(preload.frames) * channels);
    return preload;
}

ClipStream::ClipStream(std::unique_ptr<SoundReader> reader, Frames sourceOffset, Frames length, double sampleRate,
                       Frames maxBlock)
    : reader_(std::move(reader)),
      channels_(reader_->channels()),
      sourceOffset_(sourceOffset),
      length_(std::clamp<Frames>(reader_->frames() - sourceOffset, 0, length)),
      ring_(bytesFor(std::llround(kReadAheadSeconds * sampleRate))),
      scratch_(samplesFor(maxBlock)),
      readBuffer_(samplesFor(kReadChunkFrames)) {
    reader_->seek(sourceOffset_);
}

std::size_t ClipStream::samplesFor(Frames frames) const { return static_cast<std::size_t>(frames * channels_); }

std::size_t ClipStream::bytesFor(Frames frames) const { return samplesFor(frames) * sizeof(float); }

bool ClipStream::buffered() const {
    return filled_.load(std::memory_order_acquire) &&
           bufferedGeneration_.load(std::memory_order_acquire) == generation_.load(std::memory_order_acquire);
}

void ClipStream::seek(Frames local) {
    ring_.skip(ring_.readable());
    remaining_ = 0;
    expected_ = local;
    ++audioGeneration_;
    seekTarget_.store(local, std::memory_order_relaxed);
    generation_.store(audioGeneration_, std::memory_order_release);
}

std::span<const float> ClipStream::read(Frames local, Frames count,
                                        std::span<const std::shared_ptr<const Preload>> preloads) {
    Frames produced = 0;
    const auto waitingAtEnd = [&](const std::shared_ptr<const Preload>& preload) {
        return local >= preload->start && local < preload->start + preload->frames &&
               expected_ == preload->start + preload->frames;
    };
    if (const auto found = std::ranges::find_if(preloads, waitingAtEnd); found != preloads.end()) {
        const Preload& preload = **found;
        produced = std::min(count, preload.start + preload.frames - local);
        std::copy_n(preload.samples.begin() + static_cast<std::ptrdiff_t>(samplesFor(local - preload.start)),
                    samplesFor(produced), scratch_.begin());
        local += produced;
    }
    if (local != expected_ && produced < count) {
        seek(local);
    }
    const auto zero = [&](Frames frames) {
        std::fill_n(scratch_.begin() + static_cast<std::ptrdiff_t>(samplesFor(produced)), samplesFor(frames), 0.0F);
        produced += frames;
        expected_ += frames;
    };
    while (produced < count) {
        if (remaining_ == 0) {
            Header header;
            if (!readValue(ring_, header)) {
                break;
            }
            if (header.generation != audioGeneration_) {
                ring_.skip(bytesFor(header.frames));
                continue;
            }
            recordAt_ = header.start;
            remaining_ = header.frames;
        }
        if (recordAt_ < expected_) {
            const Frames late = std::min(remaining_, expected_ - recordAt_);
            ring_.skip(bytesFor(late));
            remaining_ -= late;
            recordAt_ += late;
            continue;
        }
        if (recordAt_ > expected_) {
            zero(std::min(count - produced, recordAt_ - expected_));
            continue;
        }
        const Frames frames = std::min(remaining_, count - produced);
        readInto(ring_, std::span(scratch_).subspan(samplesFor(produced), samplesFor(frames)));
        filled_.store(false, std::memory_order_relaxed);
        produced += frames;
        expected_ += frames;
        remaining_ -= frames;
        recordAt_ += frames;
    }
    zero(count - produced);
    return std::span(scratch_).first(samplesFor(count));
}

void ClipStream::poll() {
    const std::uint32_t generation = generation_.load(std::memory_order_acquire);
    if (generation != readerGeneration_) {
        readerGeneration_ = generation;
        next_ = std::clamp<Frames>(seekTarget_.load(std::memory_order_relaxed), 0, length_);
        reader_->seek(sourceOffset_ + next_);
    }
    const auto current = [&] { return generation_.load(std::memory_order_acquire) == generation; };
    while (next_ < length_ && current()) {
        const Frames frames = std::min(kReadChunkFrames, length_ - next_);
        if (ring_.writable() < sizeof(Header) + bytesFor(frames)) {
            break;
        }
        const Frames got = reader_->read(std::span(readBuffer_).first(samplesFor(frames)));
        if (got <= 0) {
            length_ = next_;
            break;
        }
        const Header header{generation, static_cast<std::uint32_t>(got), next_};
        writeRecord(ring_, header, std::span<const float>(readBuffer_).first(samplesFor(got)));
        next_ += got;
    }
    if (current()) {
        filled_.store(true, std::memory_order_relaxed);
        bufferedGeneration_.store(generation, std::memory_order_release);
    }
}

}  // namespace emerick::engine
