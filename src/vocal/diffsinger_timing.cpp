#include "emerick/vocal/diffsinger_timing.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <ranges>

namespace emerick::vocal {

namespace {

// Seconds a phone may reach into a note's edges without counting as sung on it.
constexpr double kEdge = 0.001;
// We floor predicted frames so a group whose phonemes all predict zero still splits its time.
constexpr double kLeastFrames = 0.001;

// Start times of phonemes with the given frames scaled by seconds per frame, so the last one ends at end.
std::vector<double> stretched(std::span<const double> frames, double secondsPerFrame, double end) {
    const double total = std::accumulate(frames.begin(), frames.end(), 0.0) * secondsPerFrame;
    std::vector<double> starts;
    double at = end - total;
    for (const double length : frames) {
        starts.push_back(at);
        at += length * secondsPerFrame;
    }
    return starts;
}

bool isSilence(const std::string& phoneme) { return phoneme == "SP" || phoneme == "AP"; }

// Rests take the pitch of the nearest sung note, split halfway between two.
void pitchRests(NoteTimeline& timeline) {
    const std::size_t count = timeline.rest.size();
    if (std::ranges::all_of(timeline.rest, [](std::uint8_t rest) { return rest != 0; })) {
        std::ranges::fill(timeline.pitch, 60.0F);
        return;
    }
    for (std::size_t first = 0; first < count; ++first) {
        if (timeline.rest[first] == 0) {
            continue;
        }
        std::size_t end = first;
        while (end < count && timeline.rest[end] != 0) {
            ++end;
        }
        const auto fill = [&](std::size_t from, std::size_t to, float pitch) {
            std::fill(timeline.pitch.begin() + static_cast<std::ptrdiff_t>(from),
                      timeline.pitch.begin() + static_cast<std::ptrdiff_t>(to), pitch);
        };
        if (first == 0) {
            fill(0, end, timeline.pitch[end]);
        } else if (end == count) {
            fill(first, count, timeline.pitch[first - 1]);
        } else {
            const std::size_t middle = (first + end + 1) / 2;
            fill(first, middle, timeline.pitch[first - 1]);
            fill(middle, end, timeline.pitch[end]);
        }
        first = end;
    }
}

}  // namespace

std::vector<std::int64_t> framesOf(std::span<const double> seconds, double frame) {
    std::vector<std::int64_t> frames;
    double total = 0.0;
    std::int64_t previous = 0;
    for (const double length : seconds) {
        if (length < 0.0) {
            throw SingError("a phoneme has a negative length of " + std::to_string(length) + " s");
        }
        total += length;
        const auto end = static_cast<std::int64_t>(std::nearbyint(total / frame + 0.5));
        frames.push_back(end - previous);
        previous = end;
    }
    return frames;
}

std::vector<Phone> alignSentence(const Sentence& sentence, std::span<const double> predictedFrames, double frame) {
    const std::vector<double> predicted =
        predictedFrames | std::views::transform([](double value) { return std::max(value, kLeastFrames); }) |
        std::ranges::to<std::vector>();
    std::size_t group = sentence.front().phonemes.size();
    std::vector<double> starts = stretched(std::span(predicted).subspan(1, group - 1), frame, sentence[1].start);
    for (std::size_t index = 1; index + 1 < sentence.size(); ++index) {
        const std::size_t count = sentence[index].phonemes.size();
        const auto frames = std::span(predicted).subspan(group, count);
        const double sum = std::accumulate(frames.begin(), frames.end(), 0.0);
        const std::vector<double> groupStarts =
            stretched(frames, (sentence[index + 1].start - sentence[index].start) / sum, sentence[index + 1].start);
        starts.insert(starts.end(), groupStarts.begin(), groupStarts.end());
        group += count;
    }
    const std::vector<std::string> phonemes =
        sentence | std::views::transform(&PhonemeGroup::phonemes) | std::views::join | std::ranges::to<std::vector>();
    std::vector<Phone> phones;
    for (std::size_t index = 1; index < phonemes.size(); ++index) {
        phones.push_back({.phoneme = phonemes[index],
                          .start = starts[index - 1],
                          .end = index < starts.size() ? starts[index] : sentence.back().start});
    }
    return phones;
}

std::vector<Phone> joinSentences(const std::vector<std::vector<Phone>>& sentences) {
    std::vector<Phone> phones = sentences | std::views::join | std::ranges::to<std::vector>();
    for (std::size_t index = 1; index < phones.size(); ++index) {
        Phone& before = phones[index - 1];
        Phone& phone = phones[index];
        before.end = std::max(before.start, std::min(before.end, phone.start));
        phone.start = std::max(phone.start, before.end);
        phone.end = std::max(phone.end, phone.start);
    }
    return phones;
}

std::vector<Segment> paddedSegments(const std::vector<Phone>& phones, double frame) {
    const double padding = kPaddingFrames * frame;
    std::vector<Segment> segments{{.phoneme = "SP", .length = padding, .phone = std::nullopt}};
    for (std::size_t index = 0; index < phones.size(); ++index) {
        if (index > 0 && phones[index].start > phones[index - 1].end) {
            segments.push_back(
                {.phoneme = "SP", .length = phones[index].start - phones[index - 1].end, .phone = std::nullopt});
        }
        segments.push_back(
            {.phoneme = phones[index].phoneme, .length = phones[index].end - phones[index].start, .phone = index});
    }
    segments.push_back({.phoneme = "SP", .length = padding, .phone = std::nullopt});
    return segments;
}

NoteTimeline noteTimeline(const std::vector<SungNote>& notes, const std::vector<Phone>& phones, double start,
                          double frame, std::int64_t totalFrames, const PhonemeDictionary& dictionary) {
    NoteTimeline timeline;
    std::vector<double> lengths;
    const auto add = [&](double length, int pitch, bool rest) {
        lengths.push_back(std::max(0.0, length));
        timeline.pitch.push_back(static_cast<float>(pitch));
        timeline.rest.push_back(rest ? 1 : 0);
    };
    add(notes.front().start - start, notes.front().pitch, true);
    double previousEnd = notes.front().start;
    for (const SungNote& note : notes) {
        const double end = note.start + note.length;
        if (note.start > previousEnd) {
            add(note.start - previousEnd, note.pitch, true);
        }
        const double length = end - std::max(note.start, start);
        if (continuesWord(note.lyric)) {
            add(length, note.pitch, timeline.rest.back() != 0);
        } else {
            add(length, note.pitch, std::ranges::none_of(phones, [&](const Phone& phone) {
                    return phone.end > note.start + kEdge && phone.start < end - kEdge && !isSilence(phone.phoneme) &&
                           dictionary.isVowel(phone.phoneme);
                }));
        }
        previousEnd = end;
    }
    add(kPaddingFrames * frame, notes.back().pitch, true);
    pitchRests(timeline);
    timeline.frames = fitFrames(framesOf(lengths, frame), totalFrames);
    return timeline;
}

std::vector<std::int64_t> fitFrames(std::vector<std::int64_t> frames, std::int64_t total) {
    if (frames.empty()) {
        return frames;
    }
    std::int64_t missing = total - std::accumulate(frames.begin(), frames.end(), std::int64_t{0});
    for (auto& length : std::views::reverse(frames)) {
        const std::int64_t change = std::max(missing, -length);
        length += change;
        missing -= change;
        if (missing == 0) {
            break;
        }
    }
    if (missing != 0) {
        throw SingError("cannot fit the notes into " + std::to_string(total) + " frames");
    }
    return frames;
}

std::vector<double> heldLine(std::vector<double> line, double fallback) {
    const auto first = std::ranges::find_if(line, [](double value) { return !std::isnan(value); });
    if (first == line.end()) {
        std::ranges::fill(line, fallback);
        return line;
    }
    double held = *first;
    for (double& value : line) {
        value = std::isnan(value) ? held : value;
        held = value;
    }
    return line;
}

double lineAt(std::span<const double> line, double step, double seconds) {
    if (line.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const double at = std::clamp(seconds / step, 0.0, static_cast<double>(line.size() - 1));
    const auto below = static_cast<std::size_t>(at);
    const std::size_t above = std::min(below + 1, line.size() - 1);
    const double fraction = at - static_cast<double>(below);
    const double value = line[below] + (line[above] - line[below]) * fraction;
    if (!std::isnan(value)) {
        return value;
    }
    return fraction < 0.5 ? line[below] : line[above];
}

}  // namespace emerick::vocal
