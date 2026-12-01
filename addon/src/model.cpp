#include "model.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace cinebridge::model {

using json::Value;

const char* type_name(UniformType t) {
    switch (t) {
        case UniformType::Int: return "int";
        case UniformType::Uint: return "uint";
        case UniformType::Float: return "float";
        case UniformType::Bool: return "bool";
    }
    return "float";
}

std::string make_id(const std::string& effect, const std::string& name) { return effect + "::" + name; }

std::optional<std::pair<std::string, std::string>> split_id(const std::string& id) {
    size_t p = id.find("::");
    if (p == std::string::npos || p == 0 || p + 2 >= id.size()) return std::nullopt;
    return std::make_pair(id.substr(0, p), id.substr(p + 2));
}

std::string clean_text(const std::string& s) {
    auto is_space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\0'; };
    size_t b = 0, e = s.size();
    while (b < e && is_space(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && is_space(static_cast<unsigned char>(s[e - 1]))) --e;
    std::string out;
    out.reserve(e - b);
    for (size_t i = b; i < e; ++i) {
        char c = s[i];
        out += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    }
    return out;
}

std::vector<std::string> split_items(const char* data, size_t size) {
    std::vector<std::string> items;
    if (!data || size == 0) return items;
    size_t start = 0;
    for (size_t i = 0; i < size; ++i) {
        if (data[i] == '\0') {
            if (i > start) items.emplace_back(data + start, i - start);
            start = i + 1;
        }
    }
    if (start < size) items.emplace_back(data + start, size - start);
    return items;
}

static Value single(UniformType type, double v) {
    switch (type) {
        case UniformType::Bool: return Value(v != 0.0);
        case UniformType::Int:
        case UniformType::Uint: return Value(static_cast<long long>(std::llround(v)));
        case UniformType::Float: return Value(v);
    }
    return Value(v);
}

Value value_to_json(UniformType type, const std::vector<double>& values) {
    if (values.size() == 1) return single(type, values[0]);
    Value arr = Value::array();
    for (double d : values) arr.push_back(single(type, d));
    return arr;
}

Value uniform_to_json(const UniformInfo& u) {
    Value o = Value::object();
    o["id"] = make_id(u.effect, u.name);
    o["effect"] = u.effect;
    o["name"] = u.name;
    o["type"] = type_name(u.type);
    o["components"] = u.components;
    o["value"] = value_to_json(u.type, u.values);
    o["ui_type"] = u.ui_type;
    o["label"] = u.label;
    o["category"] = u.category;
    Value items = Value::array();
    for (const auto& i : u.items) items.push_back(i);
    o["items"] = items;
    o["min"] = u.min ? Value(*u.min) : Value();
    o["max"] = u.max ? Value(*u.max) : Value();
    o["step"] = u.step ? Value(*u.step) : Value();
    o["tooltip"] = u.tooltip;
    return o;
}

Value technique_to_json(const std::string& effect, const std::string& name, bool enabled) {
    Value o = Value::object();
    o["id"] = make_id(effect, name);
    o["effect"] = effect;
    o["name"] = name;
    o["enabled"] = enabled;
    return o;
}

static std::optional<double> coerce_one(UniformType type, const Value& v) {
    if (type == UniformType::Bool) {
        if (v.is_bool()) return v.as_bool() ? 1.0 : 0.0;
        if (v.is_number()) return v.as_double() != 0.0 ? 1.0 : 0.0;
        return std::nullopt;
    }
    if (!v.is_number() || !std::isfinite(v.as_double())) return std::nullopt;
    double d = v.as_double();
    if (type == UniformType::Float) return d;
    if (std::fabs(d - std::round(d)) > 1e-9) return std::nullopt;
    d = std::round(d);
    if (type == UniformType::Uint) {
        if (d < 0 || d > 4294967295.0) return std::nullopt;
    } else if (d < -2147483648.0 || d > 2147483647.0) {
        return std::nullopt;
    }
    return d;
}

std::optional<std::vector<double>> coerce_value(UniformType type, int components, const Value& v) {
    std::vector<double> out;
    if (components <= 1) {
        auto d = coerce_one(type, v);
        if (!d) return std::nullopt;
        out.push_back(*d);
        return out;
    }
    if (!v.is_array() || static_cast<int>(v.size()) != components) return std::nullopt;
    for (const auto& item : v.items()) {
        auto d = coerce_one(type, item);
        if (!d) return std::nullopt;
        out.push_back(*d);
    }
    return out;
}

bool within_bounds(const std::string& ui_type, size_t item_count, const std::optional<double>& min, const std::optional<double>& max,
                   const std::vector<double>& values) {
    for (double v : values) {
        if (ui_type == "combo" && item_count > 0) {
            if (v < 0 || v > static_cast<double>(item_count - 1)) return false;
        } else {
            if (min && v < *min) return false;
            if (max && v > *max) return false;
        }
    }
    return true;
}

static std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

static std::string file_name_of(const std::string& path) {
    size_t p = path.find_last_of("\\/");
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::optional<std::string> resolve_preset(const std::string& arg, const std::vector<std::string>& presets) {
    if (arg.empty()) return std::nullopt;
    const bool is_path = arg.find_first_of("\\/") != std::string::npos;
    const std::string want = lower(arg);
    for (const auto& p : presets) {
        if (is_path) {
            if (lower(p) == want) return p;
        } else {
            std::string name = file_name_of(p);
            std::string stem = name.size() > 4 ? name.substr(0, name.size() - 4) : name;
            if (lower(stem) == want || lower(name) == want) return p;
        }
    }
    return std::nullopt;
}

bool is_preset_file_name(const std::string& file_name) {
    const std::string n = lower(file_name);
    if (n.size() < 5 || n.compare(n.size() - 4, 4, ".ini") != 0) return false;
    if (n == "reshade.ini" || n == "reshadegui.ini" || n == "cinebridge.ini") return false;
    // ReShade<n>.ini
    if (n.rfind("reshade", 0) == 0) {
        std::string mid = n.substr(7, n.size() - 7 - 4);
        if (!mid.empty() && std::all_of(mid.begin(), mid.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return false;
    }
    return true;
}

}  // namespace cinebridge::model
