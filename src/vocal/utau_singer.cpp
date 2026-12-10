#include "emerick/vocal/utau_singer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "emerick/vocal/pitch_line.hpp"
#include "kana.hpp"
#include "oto.hpp"
#include "world_voice.hpp"

namespace emerick::vocal {

namespace {

constexpr std::array<std::string_view, 3> kHeldVowelLyrics{"+", "+~", "-"};
constexpr double kShortestFade = 0.005;
constexpr double kReleaseFade = 0.02;

struct SungUnit {
    double start = 0.0;
    double length = 0.0;
    int pitch = 60;
    OtoEntry oto;
    std::string unaffixedAlias;

    [[nodiscard]] double end() const { return start + length; }
};

bool touches(const SungUnit& before, double start) { return std::abs(before.end() - start) <= kCurveStep; }

std::string where(std::size_t index, const SungNote& note) {
    return std::format("note {} at {:.2f} s", index + 1, note.start);
}

std::vector<std::string> aliasCandidates(const std::string& lyric, bool follows,
                                         const std::optional<std::string>& vowel) {
    std::vector<std::string> candidates;
    if (const std::optional<std::string> kana = hiraganaOf(lyric)) {
        if (follows && vowel) {
            candidates.push_back(*vowel + " " + *kana);
        }
        if (!follows) {
            candidates.push_back("- " + *kana);
        }
        candidates.push_back(*kana);
    }
    candidates.push_back(lyric);
    return candidates;
}

std::vector<SungNote> withWordsSplitAcrossPlusNotes(std::vector<SungNote> notes) {
    for (std::size_t index = 0; index < notes.size(); ++index) {
        std::size_t end = index + 1;
        while (end < notes.size() && notes[end].lyric == "+" && notes[end].phonemes.empty()) {
            ++end;
        }
        const std::vector<std::string> syllables = syllablesOf(notes[index].lyric);
        if (end > index + 1 && notes[index].phonemes.empty() && syllables.size() == end - index) {
            for (std::size_t syllable = 0; syllable < syllables.size(); ++syllable) {
                notes[index + syllable].lyric = syllables[syllable];
            }
        }
    }
    return notes;
}

std::vector<SungUnit> sungUnits(const UtauBank& bank, const Phrase& phrase) {
    std::vector<SungUnit> units;
    std::optional<std::string> vowel;
    const std::vector<SungNote> notes = withWordsSplitAcrossPlusNotes(phrase.notes);
    for (std::size_t index = 0; index < notes.size(); ++index) {
        const SungNote& note = notes[index];
        const bool follows = !units.empty() && touches(units.back(), note.start);
        if (!note.phonemes.empty()) {
            const double part = note.length / static_cast<double>(note.phonemes.size());
            for (std::size_t sound = 0; sound < note.phonemes.size(); ++sound) {
                const auto found = bank.aliases.find(note.phonemes[sound]);
                if (found == bank.aliases.end()) {
                    throw SingError(std::format("The voice has no sample for the phoneme \"{}\" on {}",
                                                note.phonemes[sound], where(index, note)));
                }
                units.push_back({.start = note.start + static_cast<double>(sound) * part,
                                 .length = part,
                                 .pitch = note.pitch,
                                 .oto = found->second,
                                 .unaffixedAlias = note.phonemes[sound]});
            }
            vowel = vowelOf(note.phonemes.back());
            continue;
        }
        std::string lyric = note.lyric;
        if (std::ranges::contains(kHeldVowelLyrics, lyric)) {
            if (follows) {
                units.back().length = note.start + note.length - units.back().start;
                continue;
            }
            if (!vowel) {
                throw SingError(std::format("The lyric \"{}\" on {} holds a vowel, but no sung note comes before it",
                                            lyric, where(index, note)));
            }
            lyric = vowelKana(*vowel);
        }
        std::optional<OtoEntry> oto;
        std::string phoneme;
        for (const std::string& candidate : aliasCandidates(lyric, follows, vowel)) {
            oto = findAlias(bank, candidate, note.pitch);
            if (oto) {
                phoneme = candidate;
                break;
            }
        }
        if (!oto) {
            throw SingError(
                std::format("The voice has no sample for the lyric \"{}\" on {}", note.lyric, where(index, note)));
        }
        units.push_back({.start = note.start,
                         .length = note.length,
                         .pitch = note.pitch,
                         .oto = *std::move(oto),
                         .unaffixedAlias = std::move(phoneme)});
        vowel = vowelOf(hiraganaOf(lyric).value_or(lyric));
    }
    return units;
}

std::ptrdiff_t stepAt(double seconds) { return std::lround(seconds / kCurveStep); }

class UtauSinger final : public Singer {
public:
    explicit UtauSinger(UtauBank bank) : bank_(std::move(bank)) {}

    std::optional<SungPhrase> sing(const Phrase& phrase, const std::atomic<bool>& stop) override {
        if (phrase.sampleRate <= 0) {
            throw SingError(std::format("Cannot sing at a sample rate of {} Hz", phrase.sampleRate));
        }
        const std::vector<SungUnit> units = sungUnits(bank_, phrase);
        const std::vector<double> line = withPitchOffset(notePitchLine(phrase), phrase);
        std::vector<double> mix(static_cast<std::size_t>(std::lround(phrase.length * phrase.sampleRate)));
        SungPhrase sung{.samples = {},
                        .sampleRate = phrase.sampleRate,
                        .pitch = std::vector<double>(line.size(), std::numeric_limits<double>::quiet_NaN()),
                        .phonemes = {},
                        .notices = {}};
        for (std::size_t index = 0; index < units.size(); ++index) {
            if (stop.load()) {
                return std::nullopt;
            }
            addUnit(units, index, line, mix, sung);
        }
        sung.samples = mix | std::views::transform([](double sample) { return static_cast<float>(sample); }) |
                       std::ranges::to<std::vector>();
        return sung;
    }

    std::string version() const override { return "utau-world-2"; }

private:
    const WorldFrames& recording(const std::filesystem::path& file, int sampleRate) {
        auto [found, added] = recordings_.try_emplace({file, sampleRate});
        if (added) {
            found->second = analyzeRecording(file, sampleRate);
        }
        return found->second;
    }

    // The unit's sample placed so its preutterance lands on the note start, its consonant kept and its vowel stretched
    // to reach the overlap of the next touching unit or the note end, sung at the pitch line.
    void addUnit(std::span<const SungUnit> units, std::size_t index, std::span<const double> line,
                 std::vector<double>& mix, SungPhrase& sung) {
        const SungUnit& unit = units[index];
        const OtoEntry& oto = unit.oto;
        const WorldFrames& source = recording(oto.file, sung.sampleRate);
        if (source.f0.empty()) {
            return;
        }
        const SungUnit* next =
            index + 1 < units.size() && touches(unit, units[index + 1].start) ? &units[index + 1] : nullptr;
        const double begin = unit.start - oto.preutterance;
        const double end = next == nullptr
                               ? unit.end()
                               : std::max(next->start - next->oto.preutterance + next->oto.overlap, unit.start);
        const double fadeIn = std::max(oto.overlap, kShortestFade);
        const double fadeOut = next == nullptr ? kReleaseFade : std::max(next->oto.overlap, kShortestFade);

        const double recorded = source.seconds();
        const double sampleEnd = oto.cutoff < 0 ? oto.offset - oto.cutoff : recorded - oto.cutoff;
        const double consonantEnd = std::clamp(oto.offset + oto.consonant, 0.0, recorded);
        const double vowelEnd = std::clamp(sampleEnd, std::min(consonantEnd + kCurveStep, recorded), recorded);
        const double consonant = consonantEnd - oto.offset;
        const double sungVowel = end - begin - consonant;
        const double stretch = sungVowel > vowelEnd - consonantEnd ? (vowelEnd - consonantEnd) / sungVowel : 1.0;

        const auto frameCount = static_cast<std::size_t>(std::ceil((end - begin) / kCurveStep)) + 1;
        const std::size_t bins = source.bins();
        WorldFrames frames{.sampleRate = sung.sampleRate,
                           .fftSize = source.fftSize,
                           .f0 = std::vector<double>(frameCount),
                           .spectrogram = std::vector<double>(frameCount * bins),
                           .aperiodicity = std::vector<double>(frameCount * bins)};
        const auto lastFrame = static_cast<double>(source.f0.size() - 1);
        for (std::size_t frame = 0; frame < frameCount; ++frame) {
            const double time = static_cast<double>(frame) * kCurveStep;
            const double from = time < consonant ? oto.offset + time : consonantEnd + (time - consonant) * stretch;
            const double position = std::clamp(from / kCurveStep, 0.0, lastFrame);
            const auto lower = static_cast<std::size_t>(position);
            const std::size_t upper = std::min(lower + 1, source.f0.size() - 1);
            const double weight = position - static_cast<double>(lower);
            for (std::size_t bin = 0; bin < bins; ++bin) {
                const auto blend = [&](const std::vector<double>& values) {
                    return std::lerp(values[lower * bins + bin], values[upper * bins + bin], weight);
                };
                frames.spectrogram[frame * bins + bin] = blend(source.spectrogram);
                frames.aperiodicity[frame * bins + bin] = blend(source.aperiodicity);
            }
            const bool voiced = time >= consonant || source.f0[static_cast<std::size_t>(std::lround(position))] > 0.0;
            if (!voiced) {
                continue;
            }
            const std::ptrdiff_t step = stepAt(begin + time);
            const bool inLine = step >= 0 && step < std::ssize(line);
            const double pitch = inLine && !std::isnan(line[static_cast<std::size_t>(step)])
                                     ? line[static_cast<std::size_t>(step)]
                                     : static_cast<double>(unit.pitch);
            frames.f0[frame] = hertzOf(pitch);
            if (inLine) {
                sung.pitch[static_cast<std::size_t>(step)] = pitch;
            }
        }

        const std::vector<double> samples =
            synthesize(frames, static_cast<std::size_t>(std::lround((end - begin) * sung.sampleRate)));
        const double rate = sung.sampleRate;
        const std::ptrdiff_t first = std::lround(begin * rate);
        for (std::size_t sample = 0; sample < samples.size(); ++sample) {
            const std::ptrdiff_t target = first + static_cast<std::ptrdiff_t>(sample);
            if (target < 0 || target >= std::ssize(mix)) {
                continue;
            }
            const double time = static_cast<double>(sample) / rate;
            const double gain = std::min({1.0, time / fadeIn, (end - begin - time) / fadeOut});
            mix[static_cast<std::size_t>(target)] += samples[sample] * std::max(0.0, gain);
        }
        const double start = std::max(0.0, begin);
        sung.phonemes.push_back({.phoneme = unit.unaffixedAlias, .start = start, .length = unit.end() - start});
    }

    UtauBank bank_;
    std::map<std::pair<std::filesystem::path, int>, WorldFrames> recordings_;
};

}  // namespace

std::unique_ptr<Singer> openUtauSinger(const std::filesystem::path& voiceFolder) {
    return std::make_unique<UtauSinger>(readUtauBank(voiceFolder));
}

}  // namespace emerick::vocal
