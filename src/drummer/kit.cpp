#include "emerick/drummer/kit.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace emerick::drummer {

namespace {

using enum Style;

constexpr auto kNearestStyles = std::to_array<std::array<Style, 3>>({
    {Highlife, Funk, Afrocuban},
    {Latin, Afrobeat, Highlife},
    {Jazz, Soul, Rock},
    {Rock, Pop, Blues},
    {Pop, Hiphop, Funk},
    {Soul, Hiphop, NewOrleans},
    {Soul, Funk, Blues},
    {Afrobeat, Reggae, Afrocuban},
    {Funk, Soul, Reggae},
    {Blues, NewOrleans, Funk},
    {Afrocuban, Jazz, Afrobeat},
    {Afrocuban, Latin, Afrobeat},
    {Funk, Jazz, Soul},
    {Rock, Dance, Soul},
    {Rock, Pop, Country},
    {Hiphop, Funk, Highlife},
    {Pop, Punk, Country},
    {Funk, Gospel, Hiphop},
});
static_assert(kNearestStyles.size() == kStyleCount);

// In Style order. Country, gospel and punk stay out because the library holds few busy grooves of theirs with a snare
// on 2 and 4 in every bar.
constexpr auto kPlaysBackbeat = std::to_array<bool>({false, false, true, false, true, false, false, false, true, false,
                                                     false, false, false, true, false, false, true, true});
static_assert(kPlaysBackbeat.size() == kStyleCount);

template <typename Value, std::size_t Size>
std::optional<Value> named(const std::array<std::string_view, Size>& names, std::string_view name) {
    const auto* const found = std::ranges::find(names, name);
    if (found == names.end()) {
        return std::nullopt;
    }
    return static_cast<Value>(found - names.begin());
}

}  // namespace

bool keepsTime(KitPiece piece) {
    using enum KitPiece;
    return piece == HiHatClosed || piece == HiHatPedal || piece == HiHatOpen || piece == Ride || piece == RideBell;
}

bool playsBackbeat(Style style) { return kPlaysBackbeat.at(index(style)); }

std::optional<KitPiece> kitPieceNamed(std::string_view name) { return named<KitPiece>(kKitPieceNames, name); }

std::optional<Style> styleNamed(std::string_view name) { return named<Style>(kStyleNames, name); }

std::span<const Style> nearestStyles(Style style) { return kNearestStyles.at(index(style)); }

}  // namespace emerick::drummer
