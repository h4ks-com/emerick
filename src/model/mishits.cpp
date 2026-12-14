#include "emerick/model/mishits.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <ranges>
#include <string_view>
#include <vector>

namespace emerick::model {

namespace {

constexpr Ticks kMinLength = core::kTicksPerQuarter / 16;
constexpr Ticks kSameSpot = core::kTicksPerQuarter / 16;
constexpr Ticks kDoubleStrike = core::kTicksPerQuarter / 8;
constexpr int kSoftBy = 25;
constexpr std::size_t kMinChord = 3;

constexpr std::array<std::string_view, 5> kReasonNames{"differsFromRepeats", "tooShort", "tooSoft", "doubleStruck",
                                                       "neighbourKey"};

struct Agreement {
    int repeats = 0;
    int hasNotes = 0;
    int samePitch = 0;

    [[nodiscard]] bool consistent() const { return samePitch > 0 && samePitch * 2 >= repeats; }
    [[nodiscard]] bool differs() const { return hasNotes > 0 && samePitch == 0 && hasNotes * 2 >= repeats; }
};

bool sameSpot(const Note& a, const Note& b) {
    return a.channel == b.channel && std::abs(a.start - b.start) <= kSameSpot;
}

Agreement agreementOf(const MidiClip& clip, const Note& note, Ticks section) {
    Agreement agreement;
    if (section <= 0) {
        return agreement;
    }
    const Ticks offset = note.start % section;
    const Ticks own = note.start / section;
    const Ticks repeats = (clip.length + section - 1) / section;
    for (Ticks repeat = 0; repeat < repeats; ++repeat) {
        if (repeat == own) {
            continue;
        }
        ++agreement.repeats;
        bool anyNote = false;
        bool samePitch = false;
        for (const Note& other : clip.notes) {
            if (other.start / section == repeat && other.channel == note.channel &&
                std::abs((other.start % section) - offset) <= kSameSpot) {
                anyNote = true;
                samePitch = samePitch || other.pitch == note.pitch;
            }
        }
        agreement.hasNotes += anyNote ? 1 : 0;
        agreement.samePitch += samePitch ? 1 : 0;
    }
    return agreement;
}

int medianVelocity(std::vector<int> velocities) {
    std::ranges::sort(velocities);
    return velocities[velocities.size() / 2];
}

std::vector<MishitReason> reasonsFor(const MidiClip& clip, const Note& note, const MishitOptions& options) {
    const Agreement agreement = agreementOf(clip, note, options.sectionLength);
    std::vector<MishitReason> reasons;
    if (agreement.differs()) {
        reasons.push_back(MishitReason::differsFromRepeats);
    }
    if (agreement.consistent()) {
        return reasons;
    }
    if (note.length < kMinLength) {
        reasons.push_back(MishitReason::tooShort);
    }
    const auto together = clip.notes | std::views::filter([&](const Note& other) { return sameSpot(note, other); }) |
                          std::ranges::to<std::vector>();
    if (together.size() >= kMinChord &&
        note.velocity <=
            medianVelocity(together | std::views::transform(&Note::velocity) | std::ranges::to<std::vector>()) -
                kSoftBy) {
        reasons.push_back(MishitReason::tooSoft);
    }
    if (std::ranges::any_of(clip.notes, [&](const Note& other) {
            return other.id != note.id && other.channel == note.channel && other.pitch == note.pitch &&
                   (other.start < note.start || (other.start == note.start && other.id.value < note.id.value)) &&
                   note.start - other.start <= kDoubleStrike;
        })) {
        reasons.push_back(MishitReason::doubleStruck);
    }
    if (std::ranges::any_of(together, [&](const Note& other) {
            return std::abs(other.pitch - note.pitch) == 1 && other.velocity > note.velocity;
        })) {
        reasons.push_back(MishitReason::neighbourKey);
    }
    return reasons;
}

}  // namespace

std::string_view mishitReasonName(MishitReason reason) { return kReasonNames.at(static_cast<std::size_t>(reason)); }

std::vector<Mishit> findMishits(const MidiClip& clip, const MishitOptions& options) {
    std::vector<Mishit> found;
    for (const Note& note : clip.notes) {
        if (std::vector<MishitReason> reasons = reasonsFor(clip, note, options); !reasons.empty()) {
            found.push_back({.note = note.id, .start = note.start, .pitch = note.pitch, .reasons = std::move(reasons)});
        }
    }
    std::ranges::stable_sort(found, {}, &Mishit::start);
    return found;
}

}  // namespace emerick::model
