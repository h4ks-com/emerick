#pragma once

#include <optional>
#include <string_view>

namespace emerick::core {

template <class Part, class Trigger>
struct TriggerMatch {
    const Part* to;
    const Trigger* trigger;
};

// The part a game event moves to, among parts in order, each with triggers that name an event and an optional from
// part. A trigger from the part that plays wins over one from any part.
template <class Part, class Id>
auto triggerFor(const auto& parts, std::string_view event, const std::optional<Id>& playing)
    -> std::optional<TriggerMatch<Part, typename decltype(Part::triggers)::value_type>> {
    using Match = TriggerMatch<Part, typename decltype(Part::triggers)::value_type>;
    std::optional<Match> fromAny;
    for (const Part& part : parts) {
        for (const auto& trigger : part.triggers) {
            if (trigger.event != event) {
                continue;
            }
            if (playing && trigger.from == playing) {
                return Match{.to = &part, .trigger = &trigger};
            }
            if (!trigger.from && !fromAny) {
                fromAny = Match{.to = &part, .trigger = &trigger};
            }
        }
    }
    return fromAny;
}

}  // namespace emerick::core
