#include "protocol.hpp"

namespace cinebridge::protocol {

using json::Value;

std::optional<Command> parse_command(const std::string& line, std::string* error) {
    auto fail = [&](const char* msg) -> std::optional<Command> {
        if (error) *error = msg;
        return std::nullopt;
    };
    Value v;
    try {
        v = Value::parse(line);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return std::nullopt;
    }
    if (!v.is_object()) return fail("Nachricht ist kein Objekt");
    const Value& type = v.get("type");
    if (!type.is_string() || type.as_string() != "cmd") return fail("type ist nicht \"cmd\"");
    const Value& cmd = v.get("cmd");
    if (!cmd.is_string() || cmd.as_string().empty()) return fail("cmd fehlt");
    const Value& req = v.get("req");
    if (!req.is_number()) return fail("req fehlt");
    Command c;
    c.req = req.as_int();
    c.cmd = cmd.as_string();
    c.params = std::move(v);
    return c;
}

std::string make_hello(const std::string& addon_version, uint32_t pid, const std::string& exe) {
    Value m = Value::object();
    m["type"] = "hello";
    m["protocol"] = kProtocolVersion;
    m["addon_version"] = addon_version;
    m["pid"] = pid;
    m["exe"] = exe;
    return m.dump();
}

std::string make_ack(int64_t req, const Result& r) {
    Value m = Value::object();
    m["type"] = "ack";
    m["req"] = static_cast<long long>(req);
    m["ok"] = r.ok;
    if (!r.value.is_null()) m["value"] = r.value;
    if (!r.ok) m["error"] = r.error.empty() ? std::string(err::Failed) : r.error;
    return m.dump();
}

std::string make_event(const std::string& topic, Value data) {
    Value m = Value::object();
    m["type"] = "event";
    m["topic"] = topic;
    if (data.is_object()) {
        for (const auto& kv : data.members()) m[kv.first] = kv.second;
    }
    return m.dump();
}

std::string make_snapshot(Value reshade, Value madvr) {
    Value m = Value::object();
    m["type"] = "snapshot";
    m["reshade"] = std::move(reshade);
    m["madvr"] = std::move(madvr);
    return m.dump();
}

std::string make_log(const std::string& level, const std::string& message) {
    Value m = Value::object();
    m["type"] = "log";
    m["level"] = level;
    m["message"] = message;
    return m.dump();
}

std::optional<std::string> get_string(const Value& p, const char* key) {
    const Value* v = p.find(key);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<double> get_number(const Value& p, const char* key) {
    const Value* v = p.find(key);
    if (v && v->is_number()) return v->as_double();
    return std::nullopt;
}
std::optional<bool> get_bool(const Value& p, const char* key) {
    const Value* v = p.find(key);
    if (v && v->is_bool()) return v->as_bool();
    return std::nullopt;
}

}  // namespace cinebridge::protocol
