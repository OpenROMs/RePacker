#include <catch2/catch_test_macros.hpp>

#include "repacker/error.h"
#include "repacker/json.h"

using repacker::Json;

TEST_CASE("JSON parses scalars, arrays and objects") {
    const Json value = Json::parse(R"({
        "name": "repacker",
        "version": 1,
        "enabled": true,
        "missing": null,
        "list": [1, 2.5, "three"],
        "nested": {"escaped": "a\"b\\c\n\t"}
    })");

    REQUIRE(value.is_object());
    CHECK(value.get_string("name") == "repacker");
    CHECK(value.get_int("version") == 1);
    CHECK(value.get_bool("enabled"));
    CHECK(value.find("missing")->is_null());
    REQUIRE(value["list"].is_array());
    CHECK(value["list"].as_array().size() == 3);
    CHECK(value["list"][1].as_double() == 2.5);
    CHECK(value["nested"].get_string("escaped") == "a\"b\\c\n\t");
}

TEST_CASE("JSON dump round-trips through parse") {
    Json root = Json::object();
    root.set("title", "OpenROM RePacker");
    root.set("count", static_cast<std::uint64_t>(42));
    Json list = Json::array();
    list.push("one");
    list.push("two");
    root.set("list", std::move(list));

    const Json parsed = Json::parse(root.dump());
    CHECK(parsed.get_string("title") == "OpenROM RePacker");
    CHECK(parsed.get_uint("count") == 42);
    REQUIRE(parsed["list"].as_array().size() == 2);
    CHECK(parsed["list"][1].as_string() == "two");
}

TEST_CASE("JSON rejects malformed documents") {
    CHECK_THROWS_AS(Json::parse("{"), repacker::Error);
    CHECK_THROWS_AS(Json::parse("{\"a\":}"), repacker::Error);
    CHECK_THROWS_AS(Json::parse("[1,]"), repacker::Error);
    CHECK_THROWS_AS(Json::parse("\"unterminated"), repacker::Error);
}

TEST_CASE("JSON accessors report type errors") {
    const Json value = Json::parse("{\"a\": 1}");
    CHECK_THROWS_AS(value["a"].as_string(), repacker::Error);
    CHECK_THROWS_AS(value["missing"], repacker::Error);
}
