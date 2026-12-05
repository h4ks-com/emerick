#include "emerick/vocal/pitch_line.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

namespace emerick::vocal {

namespace {

constexpr double kCentsPerSemitone = 100.0;

std::size_t stepAt(double seconds) { return static_cast<std::size_t>(std::max(0.0, std::round(seconds / kCurveStep))); }

}  // namespace

double hertzOf(double midiNote) { return 440.0 * std::exp2((midiNote - 69.0) / 12.0); }

std::vector<double> notePitchLine(const Phrase& phrase) {
    std::vector<double> line(stepAt(phrase.length), std::numeric_limits<double>::quiet_NaN());
    for (std::size_t index = 0; index < phrase.notes.size(); ++index) {
        const SungNote& note = phrase.notes[index];
        const std::size_t first = std::min(stepAt(note.start), line.size());
        const std::size_t end = std::min(stepAt(note.start + note.length), line.size());
        std::fill(line.begin() + static_cast<std::ptrdiff_t>(first), line.begin() + static_cast<std::ptrdiff_t>(end),
                  static_cast<double>(note.pitch));
        if (index == 0) {
            continue;
        }
        const SungNote& before = phrase.notes[index - 1];
        if (std::abs(before.start + before.length - note.start) > kCurveStep) {
            continue;
        }
        const double glide = std::min(kGlideSeconds, note.length / 2);
        const std::size_t glideEnd = std::min(stepAt(note.start + glide), end);
        for (std::size_t step = first; step < glideEnd; ++step) {
            const double progress = static_cast<double>(step - first + 1) / static_cast<double>(glideEnd - first + 1);
            const double eased = (1.0 - std::cos(progress * std::numbers::pi)) / 2.0;
            line[step] = before.pitch + (note.pitch - before.pitch) * eased;
        }
    }
    return line;
}

std::vector<double> withPitchOffset(std::vector<double> line, const Phrase& phrase) {
    const std::size_t count = std::min(line.size(), phrase.pitchOffset.size());
    for (std::size_t step = 0; step < count; ++step) {
        line[step] += phrase.pitchOffset[step] / kCentsPerSemitone;
    }
    return line;
}

}  // namespace emerick::vocal
