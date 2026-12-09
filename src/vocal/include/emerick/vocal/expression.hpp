#pragma once

#include <array>
#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace emerick::vocal {

// Constant values for a whole track, in the units, ranges and neutral values of OpenUtau's expression curves
// (GENC, VELC, BREC, ENE, TENC, VOIC), so a project reads the same in both.
struct Expression {
    double gender = 0.0;
    double velocity = 100.0;
    double breathiness = 0.0;
    double energy = 0.0;
    double tension = 0.0;
    double voicing = 100.0;

    bool operator==(const Expression&) const = default;
};

struct ExpressionField {
    std::string_view name;
    double Expression::* member;
    double minimum;
    double maximum;
    double standard;
};

inline constexpr std::array<ExpressionField, 6> kExpressionFields{{
    {.name = "gender", .member = &Expression::gender, .minimum = -100.0, .maximum = 100.0, .standard = 0.0},
    {.name = "velocity", .member = &Expression::velocity, .minimum = 0.0, .maximum = 200.0, .standard = 100.0},
    {.name = "breathiness", .member = &Expression::breathiness, .minimum = -100.0, .maximum = 100.0, .standard = 0.0},
    {.name = "energy", .member = &Expression::energy, .minimum = -100.0, .maximum = 100.0, .standard = 0.0},
    {.name = "tension", .member = &Expression::tension, .minimum = -100.0, .maximum = 100.0, .standard = 0.0},
    {.name = "voicing", .member = &Expression::voicing, .minimum = 0.0, .maximum = 100.0, .standard = 100.0},
}};

// The object of the fields' values, or only those that differ from their standard.
[[nodiscard]] nlohmann::json expressionJson(const Expression& expression, bool onlyChanged);
// The values an object holds, with the standard for the rest; it ignores values that are no numbers.
[[nodiscard]] Expression expressionFromJson(const nlohmann::json& object);
// base with the values params holds for the fields, or the error naming the field and its range.
[[nodiscard]] std::expected<Expression, std::string> expressionFromParams(const nlohmann::json& params,
                                                                          Expression base);
// The schema properties of the fields, with their range and standard.
[[nodiscard]] nlohmann::json expressionSchema();

}  // namespace emerick::vocal
