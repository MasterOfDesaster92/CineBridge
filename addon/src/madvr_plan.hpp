// CineBridge Add-on – Planung des Befehls `madvr.set_zoom` (reine Logik, plattformunabhängig, unit-getestet).
// Ergebnis ist die Folge der IMadVRCommand-Aufrufe in der von madVR vorgesehenen Reihenfolge
// (Zoom-Faktoren gelten "nach dem Zoom-Modus", `setArOverride` "vor dem Cropping").
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "json.hpp"

namespace cinebridge::madvr_plan {

struct Op {
    enum class Kind { Double, String } kind = Kind::Double;
    std::string command;  // madVR-Befehlsname, z. B. "setZoomMode"
    double number = 0.0;
    std::string text;
};

bool is_valid_zoom_mode(const std::string& mode);
bool is_valid_align_x(const std::string& v);
bool is_valid_align_y(const std::string& v);

// Parameter laut PROTOCOL.md: mode?, factor_x?, factor_y?, align_x?, align_y?, offset_x?, offset_y?, ar_override?
// Leer bei ungültigen Werten oder wenn kein einziger Parameter angegeben ist.
std::optional<std::vector<Op>> plan_zoom(const json::Value& params);

}  // namespace cinebridge::madvr_plan
