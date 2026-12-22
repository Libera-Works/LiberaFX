// #139: Core's JSON reader (liberafx/engine/Package/LbJson.h).
#include "liberafx/engine/Package/LbJson.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {
auto ok(const char* text) -> liberafx::json::Value
{
    auto value = liberafx::json::Value{};
    require(liberafx::json::parse(text, value));
    return value;
}
void bad(const std::string& text)
{
    auto value = liberafx::json::Value{};
    auto error = liberafx::json::ParseError{};
    if (liberafx::json::parse(text, value, &error) || !error.message || !value.isNull())
    {
        std::fprintf(stderr, "accepted: %s\n", text.c_str());
        std::abort();
    }
}
}

int main()
{
    using liberafx::json::Kind;
    const auto doc = ok(R"( {"kind":"sprite","count":3,"scale":-1.5e2,"on":true,"off":false,"none":null,
        "list":[1,[2,{"x":"y"}],[]],"empty":{},"name":"caf\u00e9 \ud83d\ude00 \"q\" \\ \/ \n"} )");
    require(doc.isObject() && doc.size() == 9);
    require(doc["kind"].string() == "sprite" && doc["count"].integer() == 3 && doc["scale"].number() == -150);
    require(doc["scale"].integer(-7) == -150 && ok("1.5").integer(-7) == -7);
    require(doc["on"].boolean() && !doc["off"].boolean(true) && doc["none"].isNull() && !doc.has("none"));
    require(doc["missing"].isNull() && doc["missing"]["deeper"].string("fb") == "fb" && doc["count"].string("x") == "x");
    require(doc["list"].size() == 3 && doc["list"].at(1).at(1)["x"].string() == "y" && doc["list"].at(2).size() == 0);
    require(doc["list"].at(9).isNull() && doc["empty"].isObject() && doc["empty"].size() == 0);
    require(doc["name"].string() == "caf\xC3\xA9 \xF0\x9F\x98\x80 \"q\" \\ / \n");
    require(doc.members()[0].first == "kind" && doc.at(1).integer() == 3); // document order
    require(ok("[]").isArray() && ok("\"\"").string("x").empty() && ok("0").integer(5) == 0 && ok("-0.0").number() == 0);
    require(ok("9007199254740992").integer() == 9007199254740992LL && ok("9007199254740994").integer(-1) == -1);

    for (const auto* text : {"", "{", "[1,]", "{\"a\":1,}", "{a:1}", "01", "1.", "1e", "-", "+1", "tru", "nul",
             "\"\\x\"", "\"\\ud800\"", "\"\\udc00\"", "\"a", "1 2", "{\"a\" 1}", "[1 2]", "1e999", "// c\n1"})
        bad(text);
    bad(std::string("\"a\x01\""));
    bad(std::string(65, '[') + std::string(65, ']')); // deeper than 64
    bad(R"({"width":24,"width":24})"); // a repeated member name is ambiguous
    bad(R"({"a":{"b":1,"b":2}})");
    ok(R"({"a":{"b":1},"b":{"a":2}})"); // the same name in different objects is fine
    require(ok((std::string(64, '[') + std::string(64, ']')).c_str()).isArray());
    return 0;
}
