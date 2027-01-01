// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "json.h"
#include "solidvnc/base/error.h"

using namespace solidvnc;
using sso::Json;

TEST_CASE("JSON values of all types") {
    const Json value = Json::parse(
        " {\"text\": \"a\\n\\u00e9\\ud83d\\ude00/\", \"list\": [1, -2.5e2, true, null, []],\t\"object\": {\"x\": false}} ");
    CHECK(value["text"].text() == "a\n\xC3\xA9\xF0\x9F\x98\x80/");
    const auto& list = value["list"].items();
    REQUIRE(list.size() == 5);
    CHECK(list[0].number() == 1);
    CHECK(list[1].number() == -250);
    CHECK(list[2].isTrue());
    CHECK(list[3].type() == Json::Type::Null);
    CHECK(list[4].type() == Json::Type::List);
    CHECK_FALSE(value["object"]["x"].isTrue());
    CHECK(value["none"]["none"].type() == Json::Type::Null);
    CHECK(value["text"].items().empty());
}

TEST_CASE("JSON texts that are not correct") {
    for (const char* text : {"", "{", "[1,]", "{\"a\" 1}", "{a: 1}", "\"a", "\"\\x\"", "\"\\ud800\"", "\"\\udc00\"", "\"\n\"",
                             "1 2", "tru", "1.2.3", "--1", "[1 2]", "{\"a\": 1,}", "\"\\u12\""}) {
        CAPTURE(text);
        CHECK_THROWS_AS(Json::parse(text), AuthenticationError);
    }
    CHECK_THROWS_AS(Json::parse(std::string(100000, '[')), AuthenticationError);
    CHECK_THROWS_AS(Json::parse("{\"a\": 1, \"a\": 2}")["a"], AuthenticationError);
}
