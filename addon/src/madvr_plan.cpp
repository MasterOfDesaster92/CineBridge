#include "madvr_plan.hpp"

#include <algorithm>
#include <cmath>

namespace cinebridge::madvr_plan {

using json::Value;

bool is_valid_zoom_mode(const std::string& m) {
    static const char* const kModes[] = {
        "autoDetect", "touchInside", "touchOutside", "stretch", "100%", "10%", "20%", "25%", "30%", "33%", "40%", "50%", "60%",
        "66%", "70%", "75%", "80%", "90%", "110%", "120%", "125%", "130%", "140%", "150%", "160%", "170%", "175%", "180%",
        "190%", "200%", "225%", "250%", "300%", "350%", "400%", "450%", "500%", "600%", "700%", "800%"};
    return std::any_of(std::begin(kModes), std::end(kModes), [&](const char* x) { return m == x; });
}
bool is_valid_align_x(const std::string& v) { return v == "left" || v == "center" || v == "right"; }
bool is_valid_align_y(const std::string& v) { return v == "top" || v == "center" || v == "bottom"; }

namespace {
// Zahl lesen: fehlt der Schlüssel → ok ohne Wert; falscher Typ/NaN → Fehler.
bool read_number(const Value& p, const char* key, double lo, double hi, std::optional<double>& out) {
    const Value* v = p.find(key);
    if (!v || v->is_null()) return true;
    if (!v->is_number()) return false;
    double d = v->as_double();
    if (!std::isfinite(d) || d < lo || d > hi) return false;
    out = d;
    return true;
}
bool read_text(const Value& p, const char* key, bool (*valid)(const std::string&), std::optional<std::string>& out) {
    const Value* v = p.find(key);
    if (!v || v->is_null()) return true;
    if (!v->is_string() || !valid(v->as_string())) return false;
    out = v->as_string();
    return true;
}
}  // namespace

std::optional<std::vector<Op>> plan_zoom(const Value& p) {
    std::optional<double> fx, fy, ox, oy, ar;
    std::optional<std::string> mode, ax, ay;
    if (!read_text(p, "mode", is_valid_zoom_mode, mode)) return std::nullopt;
    if (!read_number(p, "factor_x", 0.01, 100.0, fx)) return std::nullopt;
    if (!read_number(p, "factor_y", 0.01, 100.0, fy)) return std::nullopt;
    if (!read_text(p, "align_x", is_valid_align_x, ax)) return std::nullopt;
    if (!read_text(p, "align_y", is_valid_align_y, ay)) return std::nullopt;
    if (!read_number(p, "offset_x", -100.0, 100.0, ox)) return std::nullopt;
    if (!read_number(p, "offset_y", -100.0, 100.0, oy)) return std::nullopt;
    if (!read_number(p, "ar_override", 0.0, 10.0, ar)) return std::nullopt;

    std::vector<Op> ops;
    auto num = [&](const char* cmd, const std::optional<double>& v) {
        if (v) ops.push_back({Op::Kind::Double, cmd, *v, {}});
    };
    auto txt = [&](const char* cmd, const std::optional<std::string>& v) {
        if (v) ops.push_back({Op::Kind::String, cmd, 0.0, *v});
    };
    num("setArOverride", ar);
    txt("setZoomMode", mode);
    num("setZoomFactorX", fx);
    num("setZoomFactorY", fy);
    txt("setZoomAlignX", ax);
    txt("setZoomAlignY", ay);
    num("setZoomOffsetX", ox);
    num("setZoomOffsetY", oy);
    if (ops.empty()) return std::nullopt;
    return ops;
}

}  // namespace cinebridge::madvr_plan
