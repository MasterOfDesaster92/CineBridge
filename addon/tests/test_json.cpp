#include "test_util.hpp"
#include "json.hpp"

using cinebridge::json::Value;
using cinebridge::json::ParseError;

TEST(json_roundtrip_object) {
    Value o = Value::object();
    o["type"] = "event";
    o["n"] = 42;
    o["f"] = 0.5;
    o["b"] = true;
    o["z"] = Value();
    Value arr = Value::array();
    arr.push_back(1);
    arr.push_back("x");
    o["a"] = arr;
    const std::string s = o.dump();
    CHECK(s == R"({"type":"event","n":42,"f":0.5,"b":true,"z":null,"a":[1,"x"]})");
    CHECK(Value::parse(s) == o);
}

TEST(json_string_escapes_and_unicode) {
    Value v = Value::parse(R"("a\"b\\c\n\u00e4\ud83d\ude00")");
    CHECK(v.as_string() == "a\"b\\c\n\xC3\xA4\xF0\x9F\x98\x80");
    // Rückweg: Steuerzeichen werden escaped, UTF-8 bleibt
    Value s = std::string("tab\there\x01 äö");
    CHECK(s.dump() == "\"tab\\there\\u0001 äö\"");
}

TEST(json_numbers) {
    CHECK(Value::parse("123").is_int());
    CHECK(Value::parse("-7").as_int() == -7);
    CHECK(Value::parse("1.5").as_double() == 1.5);
    CHECK(Value::parse("1e3").as_double() == 1000.0);
    CHECK(Value::parse("23.976").dump() == "23.976");
    CHECK(Value(60.0).dump() == "60");
}

TEST(json_rejects_garbage) {
    for (const char* bad : {"", "{", "[1,", "{\"a\"}", "nul", "\"abc", "{\"a\":1} x", "[1 2]", "{'a':1}"}) {
        bool threw = false;
        try { Value::parse(bad); } catch (const ParseError&) { threw = true; }
        CHECK(threw);
    }
}

TEST(json_depth_limit) {
    std::string deep(200, '[');
    bool threw = false;
    try { Value::parse(deep); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

TEST(json_copy_on_write) {
    Value a = Value::object();
    a["x"] = 1;
    Value b = a;
    b["x"] = 2;
    CHECK(a.get("x").as_int() == 1);
    CHECK(b.get("x").as_int() == 2);
}

TEST(json_nonfinite_double_is_null) {
    CHECK(Value(std::nan("")).dump() == "null");
}
