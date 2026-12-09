#include "emerick/vocal/expression.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <vector>

using namespace emerick::vocal;
using Json = nlohmann::json;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("expression values read back from the json they were written to, and only changed ones are written on ask") {
    const Expression expression{.gender = 0.5, .energy = -3.0};
    CHECK(expressionJson(expression, true) == Json{{"gender", 0.5}, {"energy", -3.0}});
    CHECK(expressionJson(expression, false).size() == kExpressionFields.size());
    CHECK(expressionFromJson(expressionJson(expression, true)) == expression);
    CHECK(expressionFromJson(Json{{"gender", "loud"}}) == Expression{});
    CHECK(expressionFromJson(Json(nullptr)) == Expression{});
}

TEST_CASE("expression json keeps each value inside its field's range") {
    CHECK(expressionFromJson(Json{{"velocity", 300}}).velocity == 200);
    CHECK(expressionFromJson(Json{{"gender", -1e9}}).gender == -100);
}

TEST_CASE("expression params change only the fields they name and refuse a value out of its range") {
    const Expression base{.velocity = 150.0};
    CHECK(expressionFromParams(Json{{"gender", 25}}, base).value() == Expression{.gender = 25.0, .velocity = 150.0});
    CHECK(expressionFromParams(Json::object(), base).value() == base);
    const std::vector<Json> refused{{{"gender", 500}}, {{"velocity", 201}}, {{"voicing", -1}}, {{"tension", "x"}}};
    for (const Json& bad : refused) {
        const auto result = expressionFromParams(bad, base);
        REQUIRE_FALSE(result);
        CHECK_THAT(result.error(), ContainsSubstring(bad.begin().key()));
    }
    CHECK_THAT(expressionFromParams(Json{{"gender", 500}}, base).error(), ContainsSubstring("-100 to 100"));
}

TEST_CASE("the expression schema gives each field its range and standard") {
    const Json schema = expressionSchema();
    CHECK(schema.size() == kExpressionFields.size());
    CHECK(schema.at("velocity") == Json{{"type", "number"}, {"minimum", 0.0}, {"maximum", 200.0}, {"default", 100.0}});
}
