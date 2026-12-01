// CineBridge Add-on – Nachrichten laut docs/PROTOCOL.md §2 (Pipe). Plattformunabhängig.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "json.hpp"

namespace cinebridge::protocol {

constexpr int kProtocolVersion = 1;

// Fehlercodes in ack.error (PROTOCOL.md §2)
namespace err {
constexpr const char* NotAvailable = "not_available";
constexpr const char* UnknownId = "unknown_id";
constexpr const char* InvalidValue = "invalid_value";
constexpr const char* Timeout = "timeout";
constexpr const char* Failed = "failed";
constexpr const char* UnknownCmd = "unknown_cmd";
}  // namespace err

struct Command {
    int64_t req = 0;
    std::string cmd;
    json::Value params;  // komplettes Objekt der Nachricht (inkl. type/req/cmd)
};

struct Result {
    bool ok = false;
    json::Value value;  // null = keiner
    std::string error;

    static Result success(json::Value v = json::Value()) { return {true, std::move(v), {}}; }
    static Result failure(std::string code) { return {false, json::Value(), std::move(code)}; }
};

// Zerlegt eine Zeile der Pipe. Leere Optional-Rückgabe bei Nicht-JSON, fehlendem `cmd`/`req` oder anderem `type`.
// `error` bekommt dann eine Beschreibung (zum Loggen).
std::optional<Command> parse_command(const std::string& line, std::string* error = nullptr);

std::string make_hello(const std::string& addon_version, uint32_t pid, const std::string& exe);
std::string make_ack(int64_t req, const Result& result);
std::string make_event(const std::string& topic, json::Value data);
std::string make_snapshot(json::Value reshade, json::Value madvr);
std::string make_log(const std::string& level, const std::string& message);

// Hilfen zum Lesen von Parametern
std::optional<std::string> get_string(const json::Value& params, const char* key);
std::optional<double> get_number(const json::Value& params, const char* key);
std::optional<bool> get_bool(const json::Value& params, const char* key);

}  // namespace cinebridge::protocol
