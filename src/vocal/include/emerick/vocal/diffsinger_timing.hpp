#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "emerick/vocal/diffsinger_dictionary.hpp"
#include "emerick/vocal/diffsinger_phonemizer.hpp"
#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

// Frames of SP every model run takes before the first phone and after the last.
inline constexpr int kPaddingFrames = 8;

// A phoneme sung from start to end, in seconds from the phrase start.
struct Phone {
    std::string phoneme;
    double start = 0.0;
    double end = 0.0;

    bool operator==(const Phone&) const = default;
};

// The frames of each duration, rounded on their running sum as DiffSinger's training data is. Throws SingError on a
// negative duration.
[[nodiscard]] bool isSilence(const std::string& phoneme);

[[nodiscard]] std::vector<std::int64_t> framesOf(std::span<const double> seconds, double frame);

// The phones of a sentence from the frames the duration model predicts for each of its phonemes, SP first: the
// leading consonants keep their predicted length and end where the first note starts, and the phonemes of every
// other group stretch to fill the time until the next group starts.
[[nodiscard]] std::vector<Phone> alignSentence(const Sentence& sentence, std::span<const double> predictedFrames,
                                               double frame);

// The phones of all sentences in order, each cut to end no later than the next one starts.
[[nodiscard]] std::vector<Phone> joinSentences(const std::vector<std::vector<Phone>>& sentences);

// One stretch of a model run's timeline: a phone, or SP where phone is empty.
struct Segment {
    std::string phoneme;
    double length = 0.0;
    std::optional<std::size_t> phone;

    bool operator==(const Segment&) const = default;
};

// kPaddingFrames of SP before and after the phones, and SP over every gap between two of them.
[[nodiscard]] std::vector<Segment> paddedSegments(const std::vector<Phone>& phones, double frame);

// The note inputs of the pitch model over the padded timeline that starts at start: a rest before, between and after
// the notes, every note that holds no vowel marked as a rest, and rests sung at the pitch of their nearest note.
struct NoteTimeline {
    std::vector<std::int64_t> frames;
    std::vector<float> pitch;
    std::vector<std::uint8_t> rest;

    bool operator==(const NoteTimeline&) const = default;
};

[[nodiscard]] NoteTimeline noteTimeline(const std::vector<SungNote>& notes, const std::vector<Phone>& phones,
                                        double start, double frame, std::int64_t totalFrames,
                                        const PhonemeDictionary& dictionary);

// frames with the last ones shortened or lengthened so they add up to total.
[[nodiscard]] std::vector<std::int64_t> fitFrames(std::vector<std::int64_t> frames, std::int64_t total);

// line with every NaN replaced by the value before it, or after it at the start, or all fallback when it holds none.
[[nodiscard]] std::vector<double> heldLine(std::vector<double> line, double fallback);

// The value of a line of one value per step at seconds, interpolated, holding its ends; next to a NaN it takes the
// nearer value.
[[nodiscard]] double lineAt(std::span<const double> line, double step, double seconds);

}  // namespace emerick::vocal
