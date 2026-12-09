#include "emerick/vocal/expression.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace emerick::vocal {

namespace {

using Json = nlohmann::json;

static_assert(std::ranges::all_of(kExpressionFields, [](const ExpressionField& field) {
    return Expression{}.*field.member == field.standard;
}));

}  // namespace

Json expressionJson(const Expression& expression, bool onlyChanged) {
    Json object = Json::object();
    for (const ExpressionField& field : kExpressionFields) {
        if (!onlyChanged || expression.*field.member != field.standard) {
            object[std::string{field.name}] = expression.*field.member;
        }
    }
    return object;
}

Expression expressionFromJson(const Json& object) {
    Expression expression;
    for (const ExpressionField& field : kExpressionFields) {
        const Json value = object.is_object() ? object.value(std::string{field.name}, Json{}) : Json{};
        if (value.is_number() && std::isfinite(value.get<double>())) {
            expression.*field.member = std::clamp(value.get<double>(), field.minimum, field.maximum);
        }
    }
    return expression;
}

std::expected<Expression, std::string> expressionFromParams(const Json& params, Expression base) {
    for (const ExpressionField& field : kExpressionFields) {
        const std::string name{field.name};
        if (!params.contains(name)) {
            continue;
        }
        const Json& value = params.at(name);
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < field.minimum ||
            value.get<double>() > field.maximum) {
            return std::unexpected(std::format("{} takes a number from {} to {}", name, field.minimum, field.maximum));
        }
        base.*field.member = value.get<double>();
    }
    return base;
}

Json expressionSchema() {
    Json properties = Json::object();
    for (const ExpressionField& field : kExpressionFields) {
        properties[std::string{field.name}] = {
            {"type", "number"}, {"minimum", field.minimum}, {"maximum", field.maximum}, {"default", field.standard}};
    }
    return properties;
}

}  // namespace emerick::vocal
