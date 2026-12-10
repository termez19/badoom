#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

#include "core/json.h"

using bd::json::Value;

namespace {
bool parseFails(const std::string& text) {
    std::string err;
    Value v = bd::json::parse(text, err);
    return !err.empty() && v.isNull();
}
std::string numText(double d) { return bd::json::write(Value(d)); }
}  // namespace

TEST_CASE("json_roundtrip_soundspec_example", "[json]") {
    // PLAN 4.1 example, canonical form (no spaces).
    const std::string text =
        "{\"version\":1,"
        "\"pitch\":[{\"t\":0,\"f\":110,\"c\":-0.55},{\"t\":60,\"f\":60,\"c\":-0.35},{\"t\":200,\"f\":55,\"c\":0}],"
        "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":200,\"g\":0.9,\"c\":-0.2},{\"t\":820,\"g\":0.32,\"c\":-0.3},"
        "{\"t\":1200,\"g\":0,\"c\":0}],"
        "\"length\":1200,\"wave\":\"sine\",\"sub\":{\"on\":true,\"db\":-6,\"octave\":0},"
        "\"dirt\":{\"amount\":0,\"character\":\"torn\",\"fine\":null},"
        "\"glide\":{\"mode\":\"legato\",\"ms\":90},\"outDb\":0}";
    std::string err;
    Value v = bd::json::parse(text, err);
    REQUIRE(err.empty());
    CHECK(bd::json::write(v) == text);

    CHECK(v.num("version") == 1.0);
    CHECK(v.num("length") == 1200.0);
    CHECK(v.str("wave") == "sine");
    CHECK(v.arr("pitch").size() == 3);
    CHECK(v.arr("amp")[1].num("g") == 0.9);
    CHECK(v.obj("sub").boolean("on") == true);
    CHECK(v.obj("sub").num("db") == -6.0);
    CHECK(v.obj("dirt").has("fine"));
    CHECK(v.obj("dirt").obj("fine").isNull());
    CHECK_FALSE(v.has("nothing"));
    CHECK(v.num("nothing", 7.5) == 7.5);
    CHECK(v.str("wave", "x") == "sine");
    CHECK(v.str("nothing", "dflt") == "dflt");
    CHECK(v.arr("nothing").empty());
    CHECK(v.obj("nothing").isNull());
    CHECK(v.num("wave", 3.0) == 3.0);  // wrong type gives the default
}

TEST_CASE("json_whitespace_input_is_canonicalized", "[json]") {
    std::string err;
    Value v = bd::json::parse(" {\n \"a\" : [ 1 , 2.5 ,\ttrue ] ,\r\n \"b\":null }  ", err);
    REQUIRE(err.empty());
    CHECK(bd::json::write(v) == "{\"a\":[1,2.5,true],\"b\":null}");
}

TEST_CASE("json_number_formatting", "[json]") {
    CHECK(numText(1200) == "1200");
    CHECK(numText(0.1) == "0.1");
    CHECK(numText(-0.0) == "0");
    CHECK(numText(0.0) == "0");
    CHECK(numText(-6) == "-6");
    CHECK(numText(0.32) == "0.32");
    CHECK(numText(-0.55) == "-0.55");
    CHECK(numText(110.0) == "110");
    CHECK(numText(9007199254740992.0) == "9007199254740992");     // 2^53, still integral text
    CHECK(numText(-9007199254740992.0) == "-9007199254740992");
    CHECK(numText(1e300).find('.') == std::string::npos);
    CHECK(numText(1e300).find('e') != std::string::npos);          // past 2^53: exponent allowed
    CHECK(numText(1.5e-9).find('e') != std::string::npos);
    // Exact text, same as std::to_chars(double): fixed or scientific, whichever is shorter.
    CHECK(numText(1e-7) == "1e-07");
    CHECK(numText(1.5e-9) == "1.5e-09");
    CHECK(numText(1e300) == "1e+300");
    CHECK(numText(123456.789) == "123456.789");
    CHECK(numText(0.001) == "0.001");
    CHECK(numText(1e-5) == "1e-05");
    CHECK(numText(1e22) == "1e+22");
    CHECK(numText(1.7976931348623157e308) == "1.7976931348623157e+308");
    CHECK(numText(5e-324) == "5e-324");
    CHECK(numText(0.30000000000000004) == "0.30000000000000004");
    CHECK(numText(-2.5e-12) == "-2.5e-12");
    CHECK(numText(12003693070755665920.0) == "12003693070755665920");  // past 2^53, fixed: exact digits

    // Shortest round trip: parse(write(x)) == x bit for bit.
    const double samples[] = {0.1, 1.0 / 3.0, 3.141592653589793, 1e-7, 123456.789, 2.2250738585072014e-308,
                              1.7976931348623157e308, 5e-324, 0.30000000000000004, 48000.0, 12.5};
    for (double d : samples) {
        std::string err;
        Value v = bd::json::parse(numText(d), err);
        REQUIRE(err.empty());
        CHECK(v.asNum() == d);
    }
}

TEST_CASE("json_write_refuses_nan_and_inf", "[json]") {
    const double bad[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                          -std::numeric_limits<double>::infinity()};
    for (double d : bad) {
        std::string out = "keep";
        CHECK_FALSE(bd::json::tryWrite(Value(d), out));
        CHECK(out == "keep");
        CHECK_THROWS_AS(bd::json::write(Value(d)), std::domain_error);
    }
    Value nested = Value::object();
    nested.set("a", Value::array().push(Value(1)).push(Value(std::nan(""))));
    std::string out;
    CHECK_FALSE(bd::json::tryWrite(nested, out));
}

TEST_CASE("json_strict_errors", "[json]") {
    const char* bad[] = {
        "",             "   ",          "[1,]",         "{\"a\":1,}",   "[,1]",          "{,}",
        "{\"a\" 1}",    "{a:1}",        "{'a':1}",      "[1 2]",        "NaN",           "Infinity",
        "-Infinity",    "[NaN]",        "01",           "-",            "1.",            ".5",
        "+1",           "1e",           "1e+",          "0x10",         "tru",           "nul",
        "[1] x",        "[",            "{\"a\":",      "\"abc",        "\"a\\qb\"",     "\"\\u12\"",
        "\"\\u12G4\"",  "\"\\ud800\"",  "\"\\udc00\"",  "\"\\ud800\\u0041\"", "\"a\nb\"", "[1]]",
        "1e999",        "// c\n1",      "{\"a\":1 \"b\":2}",
    };
    for (const char* t : bad) {
        INFO("input: " << t);
        CHECK(parseFails(t));
    }
    std::string err;
    bd::json::parse("[1,]", err);
    CHECK(err.find("offset") != std::string::npos);
}

TEST_CASE("json_string_escapes_and_surrogates", "[json]") {
    std::string err;
    Value v = bd::json::parse("\"a\\n\\t\\\"\\\\\\/\\u0041\\u00e9\\u20ac\\ud83d\\ude00z\"", err);
    REQUIRE(err.empty());
    CHECK(v.asStr() == "a\n\t\"\\/A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80z");
    // Write escapes quote, backslash and control characters; keeps UTF-8 as is.
    Value s(std::string("q\"b\\c\n\x01\xC3\xA9"));
    CHECK(bd::json::write(s) == "\"q\\\"b\\\\c\\n\\u0001\xC3\xA9\"");
    // And reads it back.
    Value back = bd::json::parse(bd::json::write(s), err);
    REQUIRE(err.empty());
    CHECK(back.asStr() == s.asStr());
}

TEST_CASE("json_object_keeps_insertion_order", "[json]") {
    std::string err;
    Value v = bd::json::parse("{\"z\":1,\"a\":2,\"m\":3}", err);
    REQUIRE(err.empty());
    REQUIRE(v.members().size() == 3);
    CHECK(v.members()[0].first == "z");
    CHECK(v.members()[1].first == "a");
    CHECK(v.members()[2].first == "m");
    CHECK(bd::json::write(v) == "{\"z\":1,\"a\":2,\"m\":3}");

    Value b = Value::object();
    b.set("k2", Value(1)).set("k1", Value("x")).set("k3", Value(true));
    b.set("k2", Value(5));  // replaced in place, order unchanged
    CHECK(bd::json::write(b) == "{\"k2\":5,\"k1\":\"x\",\"k3\":true}");
    CHECK(b.size() == 3);

    // A duplicate key in the input: the last value wins, first position kept.
    Value d = bd::json::parse("{\"a\":1,\"b\":2,\"a\":3}", err);
    REQUIRE(err.empty());
    CHECK(bd::json::write(d) == "{\"a\":3,\"b\":2}");
}

TEST_CASE("json_depth_limit", "[json]") {
    auto nested = [](int depth) { return std::string(depth, '[') + std::string(depth, ']'); };
    std::string err;
    Value ok = bd::json::parse(nested(64), err);
    CHECK(err.empty());
    CHECK(ok.isArray());
    CHECK(parseFails(nested(65)));
    CHECK(parseFails(nested(10000)));

    std::string objs;
    for (int i = 0; i < 64; ++i) objs += "{\"a\":";
    objs += "1";
    objs += std::string(64, '}');
    bd::json::parse(objs, err);
    CHECK(err.empty());
    std::string tooDeep = "{\"a\":" + objs + "}";
    CHECK(parseFails(tooDeep));
}

TEST_CASE("json_empty_containers_and_literals", "[json]") {
    std::string err;
    CHECK(bd::json::write(bd::json::parse("[]", err)) == "[]");
    CHECK(bd::json::write(bd::json::parse("{}", err)) == "{}");
    CHECK(bd::json::write(bd::json::parse("true", err)) == "true");
    CHECK(bd::json::write(bd::json::parse("false", err)) == "false");
    CHECK(bd::json::write(bd::json::parse("null", err)) == "null");
    CHECK(bd::json::write(bd::json::parse("-0", err)) == "0");
    CHECK(bd::json::write(bd::json::parse("1E2", err)) == "100");
    CHECK(bd::json::write(bd::json::parse("1.50", err)) == "1.5");
    CHECK(err.empty());
}
