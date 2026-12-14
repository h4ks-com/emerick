#include "take_recorder.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

#include "emerick/core/midi.hpp"

namespace emerick::engine {

namespace {

constexpr double kRecordRingSeconds = 2.0;
constexpr std::size_t kMidiRingBytes = std::size_t{1} << 18;
constexpr Frames kSilenceChunkFrames = Frames{1} << 16;

std::filesystem::path freeTakePath(const std::filesystem::path& folder, const std::string& trackId) {
    for (int number = 1;; ++number) {
        std::filesystem::path path = folder / (trackId + "-take-" + std::to_string(number) + ".wav");
        std::error_code error;
        if (!std::filesystem::exists(path, error)) {
            return path;
        }
    }
}

}  // namespace

void TakeInbox::add(RecordedTake take) {
    const std::scoped_lock lock(mutex_);
    takes_.push_back(std::move(take));
}

std::vector<RecordedTake> TakeInbox::take() {
    const std::scoped_lock lock(mutex_);
    return std::exchange(takes_, {});
}

TakeRecorder::TakeRecorder(std::string trackId, TrackKind kind, int channels, double sampleRate, Frames maxBlock,
                           Frames captureOffset, std::filesystem::path folder, TakeInbox& inbox, SoundFiles& files)
    : trackId_(std::move(trackId)),
      trackKind_(kind),
      channels_(channels),
      sampleRate_(sampleRate),
      captureOffset_(captureOffset),
      folder_(std::move(folder)),
      inbox_(inbox),
      files_(files),
      ring_(kind == TrackKind::audio ? static_cast<std::size_t>(std::llround(kRecordRingSeconds * sampleRate)) *
                                           static_cast<std::size_t>(channels) * sizeof(float)
                                     : kMidiRingBytes),
      interleaved_(static_cast<std::size_t>(maxBlock * channels)) {}

// We destroy a recorder only after the audio thread releases it, so we can finish its take here. Only allocation and
// locking throw in here, and we treat their failure as fatal.
// NOLINTNEXTLINE(bugprone-exception-escape)
TakeRecorder::~TakeRecorder() {
    poll();
    closeTake();
}

void TakeRecorder::begin(Ticks startTick, Frames delay, Ticks cycleStart, Ticks cycleEnd) {
    owedFrames_ = 0;
    owedWraps_ = 0;
    lostMidi_ = 0;
    const Frames skip = captureOffset_ - delay;
    framesToSkip_ = std::max<Frames>(skip, 0);
    recording_ = writeKeepingRoomForEnd(Header{.kind = Kind::begin, .tick = startTick, .owedFrames = skip},
                                        std::span<const std::uint8_t>{});
    if (recording_ && cycleEnd > cycleStart) {
        recording_ = writeKeepingRoomForEnd(Header{.kind = Kind::cycle, .tick = cycleStart, .owedFrames = cycleEnd},
                                            std::span<const std::uint8_t>{});
    }
}

void TakeRecorder::flushWraps() {
    while (owedWraps_ > 0 && writeKeepingRoomForEnd(Header{.kind = Kind::wrap, .owedFrames = owedFrames_},
                                                    std::span<const std::uint8_t>{})) {
        --owedWraps_;
        owedFrames_ = 0;
    }
}

void TakeRecorder::wrap() {
    if (trackKind_ == TrackKind::audio) {
        ++owedWraps_;
        flushWraps();
    }
}

void TakeRecorder::writeAudio(std::span<const float* const> channels, Frames frames) {
    flushWraps();
    const Frames skipped = std::min(framesToSkip_, frames);
    framesToSkip_ -= skipped;
    frames -= skipped;
    if (frames == 0) {
        return;
    }
    const auto width = channels.size();
    for (std::size_t channel = 0; channel < width; ++channel) {
        for (Frames frame = 0; frame < frames; ++frame) {
            interleaved_[static_cast<std::size_t>(frame) * width + channel] = channels[channel][skipped + frame];
        }
    }
    const auto samples = std::span<const float>(interleaved_).first(static_cast<std::size_t>(frames) * width);
    if (writeKeepingRoomForEnd(
            Header{.kind = Kind::audio, .size = static_cast<std::uint32_t>(frames), .owedFrames = owedFrames_},
            samples)) {
        owedFrames_ = 0;
    } else {
        owedFrames_ += frames;
    }
}

void TakeRecorder::writeMidi(Ticks tick, std::uint32_t pass, std::span<const std::uint8_t> bytes) {
    if (!writeKeepingRoomForEnd(
            Header{.kind = Kind::midi, .size = static_cast<std::uint32_t>(bytes.size()), .pass = pass, .tick = tick},
            bytes)) {
        ++lostMidi_;
    }
}

template <class T>
bool TakeRecorder::writeKeepingRoomForEnd(const Header& header, std::span<const T> payload) {
    return ring_.writable() >= 2 * sizeof(Header) + payload.size_bytes() && writeRecord(ring_, header, payload);
}

void TakeRecorder::end(std::uint32_t pass) {
    flushWraps();
    writeRecord(ring_, Header{.kind = Kind::end, .size = lostMidi_, .pass = pass, .owedFrames = owedFrames_});
    recording_ = false;
}

void TakeRecorder::poll() {
    Header header;
    while (readValue(ring_, header)) {
        switch (header.kind) {
            case Kind::begin:
                closeTake();
                shift_ = header.owedFrames;
                cycleStart_ = 0;
                cycleEnd_ = 0;
                pass_ = 0;
                streamFrames_ = 0;
                tail_.clear();
                cuts_.clear();
                startPending_ = false;
                heldNotes_.fill(0);
                start(header.tick);
                writeZeros(std::max<Frames>(-shift_, 0));
                break;
            case Kind::cycle:
                cycleStart_ = header.tick;
                cycleEnd_ = header.owedFrames;
                if (take_) {
                    take_->cycled = true;
                }
                break;
            case Kind::audio:
                writeSilence(header.owedFrames);
                readSamples(header.size);
                break;
            case Kind::wrap:
                writeSilence(header.owedFrames);
                cuts_.push_back(streamFrames_ + shift_);
                break;
            case Kind::midi:
                bytes_.resize(header.size);
                readInto(ring_, std::span(bytes_));
                advanceMidiPass(header.pass);
                if (take_) {
                    holdNote(bytes_);
                    addMidi(header.tick - take_->startTick, bytes_);
                }
                break;
            case Kind::end:
                writeSilence(header.owedFrames);
                if (trackKind_ == TrackKind::audio) {
                    drain(true);
                } else {
                    advanceMidiPass(header.pass);
                }
                if (take_) {
                    take_->droppedMidiEvents = header.size;
                }
                finish();
                break;
        }
    }
}

void TakeRecorder::closeTake() {
    if (trackKind_ == TrackKind::audio) {
        drain(true);
    }
    finish();
}

void TakeRecorder::addMidi(Ticks relativeTick, std::span<const std::uint8_t> bytes) {
    take_->midiEvents.push_back({relativeTick, {bytes.begin(), bytes.end()}});
    const std::scoped_lock lock(progressMutex_);
    if (progress_) {
        progress_->midiEvents.push_back(take_->midiEvents.back());
    }
}

void TakeRecorder::holdNote(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 3) {
        return;
    }
    const auto type = static_cast<std::uint8_t>(bytes[0] & 0xF0);
    const std::size_t note = static_cast<std::size_t>(bytes[0] & 0x0F) * 128 + (bytes[1] & 0x7F);
    if (type == core::midi::kNoteOn && bytes[2] > 0) {
        heldNotes_[note] = bytes[2];
    } else if (type == core::midi::kNoteOn || type == core::midi::kNoteOff) {
        heldNotes_[note] = 0;
    }
}

// A note still on at a cycle end stops there in the take that ends and starts again in the take that begins.
void TakeRecorder::advanceMidiPass(std::uint32_t to) {
    while (pass_ < to) {
        const auto held = [&](auto&& send) {
            for (std::size_t note = 0; note < heldNotes_.size(); ++note) {
                if (heldNotes_[note] > 0) {
                    send(static_cast<std::uint8_t>(note / 128), static_cast<std::uint8_t>(note % 128),
                         heldNotes_[note]);
                }
            }
        };
        if (take_) {
            held([&](std::uint8_t channel, std::uint8_t note, std::uint8_t) {
                addMidi(
                    cycleEnd_ - take_->startTick,
                    std::array<std::uint8_t, 3>{static_cast<std::uint8_t>(core::midi::kNoteOff | channel), note, 0});
            });
            take_->endTick = cycleEnd_;
        }
        finish();
        ++pass_;
        start(cycleStart_);
        held([&](std::uint8_t channel, std::uint8_t note, std::uint8_t velocity) {
            addMidi(0, std::array<std::uint8_t, 3>{static_cast<std::uint8_t>(core::midi::kNoteOn | channel), note,
                                                   velocity});
        });
    }
}

void TakeRecorder::start(Ticks startTick) {
    take_ = RecordedTake{.trackId = trackId_,
                         .startTick = startTick,
                         .cycled = cycleEnd_ > cycleStart_,
                         .pass = pass_,
                         .endTick = 0,
                         .audioFile = {},
                         .midiEvents = {},
                         .error = {},
                         .samples = 0,
                         .clippedSamples = 0,
                         .channelPeaks = std::vector<float>(static_cast<std::size_t>(channels_), 0.0F),
                         .nonFiniteSamples = 0,
                         .droppedFrames = 0,
                         .droppedMidiEvents = 0};
    peakFrames_ = 0;
    std::filesystem::path audioFile;
    if (trackKind_ == TrackKind::audio) {
        const std::filesystem::path path = freeTakePath(folder_, trackId_);
        auto created = files_.create(path, channels_, sampleRate_);
        if (created) {
            file_ = std::move(*created);
            audioFile = path;
            take_->audioFile = path;
        } else {
            markDamaged("cannot write " + path.string() + ": " + created.error());
        }
    }
    const std::scoped_lock lock(progressMutex_);
    progress_ = TakeProgress{.trackId = trackId_,
                             .take = ++takes_,
                             .startTick = startTick,
                             .audioFile = std::move(audioFile),
                             .frames = 0,
                             .midiEvents = {},
                             .peakMinimum = {},
                             .peakMaximum = {}};
}

std::optional<TakeProgress> TakeRecorder::takeProgress() {
    const std::scoped_lock lock(progressMutex_);
    if (!progress_) {
        return std::nullopt;
    }
    TakeProgress read = *progress_;
    progress_->midiEvents.clear();
    progress_->peakMinimum.clear();
    progress_->peakMaximum.clear();
    return read;
}

void TakeRecorder::writeSilence(Frames frames) {
    if (take_) {
        take_->droppedFrames += frames;
    }
    while (frames > 0) {
        const auto chunk = static_cast<std::uint32_t>(std::min(frames, kSilenceChunkFrames));
        samples_.assign(static_cast<std::size_t>(chunk) * static_cast<std::size_t>(channels_), 0.0F);
        addToStream(samples_);
        frames -= chunk;
    }
}

void TakeRecorder::writeZeros(Frames frames) {
    if (!take_) {
        return;
    }
    while (frames > 0) {
        const auto chunk = static_cast<std::uint32_t>(std::min(frames, kSilenceChunkFrames));
        samples_.assign(static_cast<std::size_t>(chunk) * static_cast<std::size_t>(channels_), 0.0F);
        writeToFile(chunk);
        frames -= chunk;
    }
}

void TakeRecorder::readSamples(std::uint32_t frames) {
    samples_.resize(static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels_));
    readInto(ring_, std::span(samples_));
    addToStream(samples_);
}

void TakeRecorder::addToStream(std::span<const float> samples) {
    tail_.insert(tail_.end(), samples.begin(), samples.end());
    streamFrames_ += static_cast<Frames>(samples.size()) / channels_;
    drain(false);
}

// The writer holds back as many frames as a cut may reach before the newest one, so a take shifted later still gets the
// end of the pass before. A cut at or after the stream's end waits for more audio, and the last pass ends where the
// stream ends.
void TakeRecorder::drain(bool final) {
    const Frames limit = streamFrames_ - (final ? 0 : std::max<Frames>(-shift_, 0));
    const auto tailStart = [&] { return streamFrames_ - static_cast<Frames>(tail_.size()) / channels_; };
    while (!cuts_.empty()) {
        const Frames cut = std::max(cuts_.front(), tailStart());
        if (cut > limit || (final && cut >= streamFrames_)) {
            break;
        }
        emit(cut - tailStart());
        cuts_.pop_front();
        if (take_) {
            take_->endTick = cycleEnd_;
        }
        finish();
        startPending_ = true;
        ++pass_;
    }
    emit(limit - tailStart());
    if (final) {
        cuts_.clear();
    }
}

void TakeRecorder::emit(Frames frames) {
    if (frames <= 0) {
        return;
    }
    if (startPending_) {
        startPending_ = false;
        start(cycleStart_);
    }
    const auto count = static_cast<std::ptrdiff_t>(frames * channels_);
    samples_.assign(tail_.begin(), tail_.begin() + count);
    tail_.erase(tail_.begin(), tail_.begin() + count);
    if (!take_) {
        return;
    }
    const auto nonFinite = [](float sample) { return !std::isfinite(sample); };
    take_->nonFiniteSamples += static_cast<std::uint64_t>(std::ranges::count_if(samples_, nonFinite));
    std::ranges::replace_if(samples_, nonFinite, 0.0F);
    take_->samples += samples_.size();
    take_->clippedSamples += static_cast<std::uint64_t>(
        std::ranges::count_if(samples_, [](float sample) { return std::abs(sample) >= kFullScale; }));
    writeToFile(static_cast<std::uint32_t>(frames));
}

void TakeRecorder::writeToFile(std::uint32_t frames) {
    if (!take_ || !file_) {
        return;
    }
    RecordedTake& take = *take_;
    if (!file_->write(
            std::span(samples_).first(static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels_)))) {
        markDamaged("cannot write all audio to " + take.audioFile.string());
    }
    addPeaks(frames, take.channelPeaks);
}

void TakeRecorder::addPeaks(std::uint32_t frames, std::vector<float>& channelPeaks) {
    const auto width = static_cast<std::size_t>(channels_);
    std::vector<float> minimum;
    std::vector<float> maximum;
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const std::span<const float> samples = std::span(samples_).subspan(frame * width, width);
        const auto [low, high] = std::ranges::minmax(samples);
        for (std::size_t channel = 0; channel < width; ++channel) {
            channelPeaks[channel] = std::max(channelPeaks[channel], std::abs(samples[channel]));
        }
        peakLow_ = peakFrames_ == 0 ? low : std::min(peakLow_, low);
        peakHigh_ = peakFrames_ == 0 ? high : std::max(peakHigh_, high);
        if (++peakFrames_ == kTakePeakFrames) {
            minimum.push_back(peakLow_);
            maximum.push_back(peakHigh_);
            peakFrames_ = 0;
        }
    }
    const std::scoped_lock lock(progressMutex_);
    if (!progress_) {
        return;
    }
    progress_->frames += frames;
    progress_->peakMinimum.insert(progress_->peakMinimum.end(), minimum.begin(), minimum.end());
    progress_->peakMaximum.insert(progress_->peakMaximum.end(), maximum.begin(), maximum.end());
}

void TakeRecorder::markDamaged(std::string error) {
    if (take_ && take_->error.empty()) {
        take_->error = std::move(error);
    }
}

// We end the progress before the take reaches the inbox, so a reader that sees the take never sees its progress again.
void TakeRecorder::finish() {
    {
        const std::scoped_lock lock(progressMutex_);
        progress_.reset();
    }
    file_.reset();
    if (take_ && (trackKind_ == TrackKind::audio || !take_->midiEvents.empty())) {
        inbox_.add(std::move(*take_));
    }
    take_.reset();
}

}  // namespace emerick::engine
