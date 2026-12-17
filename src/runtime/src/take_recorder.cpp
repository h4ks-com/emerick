#include "take_recorder.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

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
    inputFrames_ = 0;
    pendingWrapCount_ = 0;
    lostMidi_ = 0;
    const Frames skip = captureOffset_ - delay;
    framesToSkip_ = std::max<Frames>(skip, 0);
    recording_ = writeKeepingRoomForEnd(
        Record<BeginRecord>{.header = {.kind = Kind::begin}, .body = {.startTick = startTick, .shift = skip}});
    if (recording_ && cycleEnd > cycleStart) {
        recording_ = writeKeepingRoomForEnd(
            Record<CycleRecord>{.header = {.kind = Kind::cycle}, .body = {.start = cycleStart, .end = cycleEnd}});
    }
}

void TakeRecorder::flushWraps() {
    std::size_t sent = 0;
    while (sent < pendingWrapCount_ &&
           writeKeepingRoomForEnd(Record<WrapRecord>{.header = {.kind = Kind::wrap, .owedFrames = owedFrames_},
                                                     .body = {.inputFrames = pendingWraps_[sent]}})) {
        owedFrames_ = 0;
        ++sent;
    }
    std::copy(pendingWraps_.begin() + static_cast<std::ptrdiff_t>(sent),
              pendingWraps_.begin() + static_cast<std::ptrdiff_t>(pendingWrapCount_), pendingWraps_.begin());
    pendingWrapCount_ -= sent;
}

void TakeRecorder::wrap() {
    if (trackKind_ == TrackKind::audio && pendingWrapCount_ < kMaxPendingWraps) {
        pendingWraps_[pendingWrapCount_++] = inputFrames_;
        flushWraps();
    }
}

void TakeRecorder::writeAudio(std::span<const float* const> channels, Frames frames) {
    flushWraps();
    inputFrames_ += frames;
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
            Record<MidiRecord>{.header = {.kind = Kind::midi, .size = static_cast<std::uint32_t>(bytes.size())},
                               .body = {.tick = tick, .pass = pass}},
            bytes)) {
        ++lostMidi_;
    }
}

template <class Head, class T>
bool TakeRecorder::writeKeepingRoomForEnd(const Head& head, std::span<const T> payload) {
    return ring_.writable() >= sizeof(Head) + sizeof(Record<EndRecord>) + payload.size_bytes() &&
           writeRecord(ring_, head, payload);
}

void TakeRecorder::end(std::uint32_t pass) {
    flushWraps();
    writeRecord(ring_, Record<EndRecord>{.header = {.kind = Kind::end, .owedFrames = owedFrames_},
                                         .body = {.pass = pass, .lostMidi = lostMidi_}});
    recording_ = false;
}

void TakeRecorder::poll() {
    Header header;
    while (readValue(ring_, header)) {
        switch (header.kind) {
            case Kind::begin: {
                BeginRecord body;
                readValue(ring_, body);
                closeTake();
                shift_ = body.shift;
                cycleStart_ = 0;
                cycleEnd_ = 0;
                pass_ = 0;
                streamFrames_ = 0;
                tail_.clear();
                cuts_.clear();
                startPending_ = false;
                held_.clear();
                controllersInTake_ = true;
                start(body.startTick);
                writeZeros(std::max<Frames>(-shift_, 0));
                break;
            }
            case Kind::cycle: {
                CycleRecord body;
                readValue(ring_, body);
                cycleStart_ = body.start;
                cycleEnd_ = body.end;
                if (take_) {
                    take_->cycled = true;
                }
                break;
            }
            case Kind::audio:
                writeSilence(header.owedFrames);
                readSamples(header.size);
                break;
            case Kind::wrap: {
                WrapRecord body;
                readValue(ring_, body);
                writeSilence(header.owedFrames);
                cuts_.push_back(body.inputFrames + std::min<Frames>(shift_, 0));
                break;
            }
            case Kind::midi: {
                MidiRecord body;
                readValue(ring_, body);
                bytes_.resize(header.size);
                readInto(ring_, std::span(bytes_));
                advanceMidiPass(body.pass);
                if (!controllersInTake_) {
                    controllersInTake_ = true;
                    for (const MidiMessage3& message : held_.controllerRestores()) {
                        addMidi(cycleStart_, message);
                    }
                }
                held_.observe(bytes_);
                addMidi(body.tick, bytes_);
                break;
            }
            case Kind::end: {
                EndRecord body;
                readValue(ring_, body);
                writeSilence(header.owedFrames);
                if (trackKind_ == TrackKind::audio) {
                    drain(true);
                } else {
                    advanceMidiPass(body.pass);
                }
                if (take_) {
                    take_->droppedMidiEvents = body.lostMidi;
                }
                finish();
                break;
            }
        }
    }
}

void TakeRecorder::closeTake() {
    if (trackKind_ == TrackKind::audio) {
        drain(true);
    }
    finish();
}

void TakeRecorder::addMidi(Ticks tick, std::span<const std::uint8_t> bytes) {
    if (!take_) {
        return;
    }
    take_->midiEvents.push_back({tick - take_->startTick, {bytes.begin(), bytes.end()}});
    const std::scoped_lock lock(progressMutex_);
    if (progress_) {
        progress_->midiEvents.push_back(take_->midiEvents.back());
    }
}

// A cycle end stops what the take holds, and the next take starts it again. A pass that plays nothing keeps only the
// notes still sounding with the controllers they sound with, so a parked controller makes no take of its own.
void TakeRecorder::advanceMidiPass(std::uint32_t to) {
    while (pass_ < to) {
        for (const MidiMessage3& message : held_.noteReleases()) {
            addMidi(cycleEnd_, message);
        }
        if (controllersInTake_) {
            for (const MidiMessage3& message : held_.controllerReleases()) {
                addMidi(cycleEnd_, message);
            }
        }
        if (take_) {
            take_->endTick = cycleEnd_;
        }
        finish();
        ++pass_;
        start(cycleStart_);
        const std::vector<MidiMessage3> notes = held_.noteRestores();
        controllersInTake_ = !notes.empty();
        if (controllersInTake_) {
            for (const MidiMessage3& message : held_.controllerRestores()) {
                addMidi(cycleStart_, message);
            }
        }
        for (const MidiMessage3& message : notes) {
            addMidi(cycleStart_, message);
        }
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
