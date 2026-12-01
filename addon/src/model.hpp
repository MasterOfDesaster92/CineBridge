// CineBridge Add-on – Zustandsmodell und reine Hilfsfunktionen (plattformunabhängig, unit-getestet).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "json.hpp"

namespace cinebridge::model {

enum class UniformType { Int, Uint, Float, Bool };

const char* type_name(UniformType t);

struct UniformInfo {
    std::string effect;
    std::string name;
    UniformType type = UniformType::Float;
    int components = 1;
    std::vector<double> values;  // components Werte (bool: 0/1)
    std::string ui_type;
    std::string label;
    std::string category;
    std::vector<std::string> items;
    std::optional<double> min, max, step;
    std::string tooltip;
};

// "effect::name" – stabile Kennung eines Uniforms bzw. einer Technik
std::string make_id(const std::string& effect, const std::string& name);
// Trennt an der ersten "::" (Effektnamen enthalten kein "::"). Leer bei Syntaxfehler.
std::optional<std::pair<std::string, std::string>> split_id(const std::string& id);

// Whitespace (inkl. Zeilenumbrüche und NUL) an beiden Enden entfernen; innere Zeilenumbrüche → Leerzeichen.
std::string clean_text(const std::string& s);
// ui_items: durch NUL getrennte Zeichenketten, abschließendes NUL möglich.
std::vector<std::string> split_items(const char* data, size_t size);

json::Value value_to_json(UniformType type, const std::vector<double>& values);
json::Value uniform_to_json(const UniformInfo& u);
json::Value technique_to_json(const std::string& effect, const std::string& name, bool enabled);

// Wert aus HA/Companion prüfen und in `components` Zahlen umwandeln.
// Fehler (leer): falscher Typ, falsche Länge, NaN/Inf, nicht ganzzahlig bei int/uint, negativ bei uint.
std::optional<std::vector<double>> coerce_value(UniformType type, int components, const json::Value& v);

// Preset-Auflösung: `arg` ist ein Pfad (enthält Trenner oder endet auf .ini) oder ein Name ohne .ini.
// Ergebnis ist immer ein Eintrag aus `presets` (Vergleich ohne Beachtung der Groß-/Kleinschreibung), sonst leer.
std::optional<std::string> resolve_preset(const std::string& arg, const std::vector<std::string>& presets);

// Wertebereich prüfen: bei `combo` mit Items nur 0..items-1; sonst, falls ui_min/ui_max gesetzt sind, innerhalb davon.
// Float-Werte werden ohne Toleranz geprüft (ReShade begrenzt selbst nicht, daher prüfen wir hier).
bool within_bounds(const std::string& ui_type, size_t item_count, const std::optional<double>& min, const std::optional<double>& max,
                   const std::vector<double>& values);

// Preset-Liste: nur *.ini, ohne ReShade.ini und ReShade<n>.ini. Ergebnis sortiert (ohne Groß-/Kleinschreibung).
bool is_preset_file_name(const std::string& file_name);

}  // namespace cinebridge::model
