#include "protocol.hpp"
#include "test_util.hpp"

using namespace cinebridge;
using namespace cinebridge::protocol;
using json::Value;

TEST(protocol_parse_command) {
    std::string err;
    auto c = parse_command(R"({"type":"cmd","req":17,"cmd":"reshade.set_uniform","id":"a.fx::b","value":3})", &err);
    CHECK(c.has_value());
    CHECK(c->req == 17);
    CHECK(c->cmd == "reshade.set_uniform");
    CHECK(get_string(c->params, "id") == "a.fx::b");
    CHECK(get_number(c->params, "value") == 3.0);
    CHECK(!get_bool(c->params, "value").has_value());
}

TEST(protocol_parse_command_rejects) {
    std::string err;
    CHECK(!parse_command("not json", &err) && !err.empty());
    CHECK(!parse_command(R"({"type":"cmd","cmd":"x"})", &err));            // req fehlt
    CHECK(!parse_command(R"({"type":"cmd","req":1})", &err));              // cmd fehlt
    CHECK(!parse_command(R"({"type":"hello","req":1,"cmd":"x"})", &err));  // falscher type
    CHECK(!parse_command("[1]", &err));
}

TEST(protocol_ack) {
    CHECK(make_ack(5, Result::success(4)) == R"({"type":"ack","req":5,"ok":true,"value":4})");
    CHECK(make_ack(5, Result::success()) == R"({"type":"ack","req":5,"ok":true})");
    CHECK(make_ack(6, Result::failure(err::Timeout)) == R"({"type":"ack","req":6,"ok":false,"error":"timeout"})");
}

TEST(protocol_event_is_flat) {
    Value d = Value::object();
    d["id"] = "a::b";
    d["value"] = 2;
    CHECK(make_event("reshade.uniform", d) == R"({"type":"event","topic":"reshade.uniform","id":"a::b","value":2})");
}

TEST(protocol_hello_and_snapshot) {
    CHECK(make_hello("0.1.0", 1234, "mpc-hc64.exe") ==
          R"({"type":"hello","protocol":1,"addon_version":"0.1.0","pid":1234,"exe":"mpc-hc64.exe"})");
    Value r = Value::object();
    r["available"] = false;
    Value m = Value::object();
    m["available"] = false;
    CHECK(make_snapshot(r, m) == R"({"type":"snapshot","reshade":{"available":false},"madvr":{"available":false}})");
}
