#include "reshade_host.hpp"

#include <windows.h>
#include <psapi.h>
#include <winver.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <reshade.hpp>

#include "hub.hpp"
#include "log.hpp"
#include "model.hpp"
#include "protocol.hpp"
#include "winutil.hpp"

namespace cinebridge::reshade_host {

namespace {

using namespace reshade::api;
using json::Value;
using model::UniformInfo;
using model::UniformType;
using protocol::Result;
namespace err = protocol::err;

// ---------------------------------------------------------------------------------------------
// Hilfen
// ---------------------------------------------------------------------------------------------
long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// MPC-HC erzeugt mehrere Effect-Runtimes; relevant ist nur die auf dem madVR-Fenster.
bool is_madvr_runtime(effect_runtime* rt) {
    HWND hwnd = static_cast<HWND>(rt->get_hwnd());
    if (!hwnd) return false;
    wchar_t cls[64] = L"";
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) == 0) return false;
    return wcscmp(cls, L"madVR") == 0;
}

std::string get_name(effect_runtime* rt, effect_uniform_variable v) {
    char buf[512] = "";
    size_t size = sizeof(buf);
    rt->get_uniform_variable_name(v, buf, &size);
    return buf;
}
std::string get_effect(effect_runtime* rt, effect_uniform_variable v) {
    char buf[512] = "";
    size_t size = sizeof(buf);
    rt->get_uniform_variable_effect_name(v, buf, &size);
    return buf;
}
std::string get_name(effect_runtime* rt, effect_technique t) {
    char buf[512] = "";
    size_t size = sizeof(buf);
    rt->get_technique_name(t, buf, &size);
    return buf;
}
std::string get_effect(effect_runtime* rt, effect_technique t) {
    char buf[512] = "";
    size_t size = sizeof(buf);
    rt->get_technique_effect_name(t, buf, &size);
    return buf;
}

std::string current_preset(effect_runtime* rt) {
    char buf[2048] = "";
    size_t size = sizeof(buf);
    rt->get_current_preset_path(buf, &size);
    return buf;
}

// Annotation als Rohdaten (Zeichenketten können NUL-getrennte Listen sein, z. B. ui_items).
std::vector<char> annotation_raw(effect_runtime* rt, effect_uniform_variable v, const char* name) {
    std::vector<char> buf(16384);
    size_t size = buf.size();
    if (!rt->get_annotation_string_from_uniform_variable(v, name, buf.data(), &size)) return {};
    size = std::min(size, buf.size());
    buf.resize(size);
    return buf;
}
std::string annotation_text(effect_runtime* rt, effect_uniform_variable v, const char* name) {
    std::vector<char> raw = annotation_raw(rt, v, name);
    return model::clean_text(std::string(raw.data(), raw.size()));
}
std::optional<double> annotation_number(effect_runtime* rt, effect_uniform_variable v, const char* name) {
    float f = 0;
    if (rt->get_annotation_float_from_uniform_variable(v, name, &f, 1)) return static_cast<double>(f);
    int32_t i = 0;
    if (rt->get_annotation_int_from_uniform_variable(v, name, &i, 1)) return static_cast<double>(i);
    return std::nullopt;
}
bool annotation_flag(effect_runtime* rt, effect_uniform_variable v, const char* name) {
    bool b = false;
    return rt->get_annotation_bool_from_uniform_variable(v, name, &b, 1) && b;
}

bool uniform_type(effect_runtime* rt, effect_uniform_variable v, UniformType& type, int& components, bool& is_array) {
    format f = format::unknown;
    uint32_t rows = 1, cols = 1, len = 0;
    rt->get_uniform_variable_type(v, &f, &rows, &cols, &len);
    switch (f) {
        case format::r32_typeless: type = UniformType::Bool; break;
        case format::r32_float: type = UniformType::Float; break;
        case format::r32_sint: type = UniformType::Int; break;
        case format::r32_uint: type = UniformType::Uint; break;
        default: return false;
    }
    components = static_cast<int>(std::max<uint32_t>(1, rows * cols));
    if (components > 16) return false;
    is_array = len > 0;
    return true;
}

std::vector<double> read_values(effect_runtime* rt, effect_uniform_variable v, UniformType type, int n) {
    std::vector<double> out(static_cast<size_t>(n), 0.0);
    switch (type) {
        case UniformType::Float: {
            float x[16] = {};
            rt->get_uniform_value_float(v, x, static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) out[static_cast<size_t>(i)] = x[i];
            break;
        }
        case UniformType::Int: {
            int32_t x[16] = {};
            rt->get_uniform_value_int(v, x, static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) out[static_cast<size_t>(i)] = x[i];
            break;
        }
        case UniformType::Uint: {
            uint32_t x[16] = {};
            rt->get_uniform_value_uint(v, x, static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) out[static_cast<size_t>(i)] = x[i];
            break;
        }
        case UniformType::Bool: {
            bool x[16] = {};
            rt->get_uniform_value_bool(v, x, static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) out[static_cast<size_t>(i)] = x[i] ? 1.0 : 0.0;
            break;
        }
    }
    return out;
}

void write_values(effect_runtime* rt, effect_uniform_variable v, UniformType type, const std::vector<double>& vals) {
    const size_t n = vals.size();
    switch (type) {
        case UniformType::Float: {
            float x[16] = {};
            for (size_t i = 0; i < n; ++i) x[i] = static_cast<float>(vals[i]);
            rt->set_uniform_value_float(v, x, n);
            break;
        }
        case UniformType::Int: {
            int32_t x[16] = {};
            for (size_t i = 0; i < n; ++i) x[i] = static_cast<int32_t>(vals[i]);
            rt->set_uniform_value_int(v, x, n);
            break;
        }
        case UniformType::Uint: {
            uint32_t x[16] = {};
            for (size_t i = 0; i < n; ++i) x[i] = static_cast<uint32_t>(vals[i]);
            rt->set_uniform_value_uint(v, x, n);
            break;
        }
        case UniformType::Bool: {
            bool x[16] = {};
            for (size_t i = 0; i < n; ++i) x[i] = vals[i] != 0.0;
            rt->set_uniform_value_bool(v, x, n);
            break;
        }
    }
}

// Für den Anwender sichtbare Uniforms: keine Arrays, nichts mit `source` (ReShade-intern) oder `hidden`.
std::optional<UniformInfo> read_uniform(effect_runtime* rt, effect_uniform_variable v) {
    UniformInfo u;
    bool is_array = false;
    if (!uniform_type(rt, v, u.type, u.components, is_array) || is_array) return std::nullopt;
    if (!annotation_raw(rt, v, "source").empty() || annotation_flag(rt, v, "hidden")) return std::nullopt;
    u.effect = get_effect(rt, v);
    u.name = get_name(rt, v);
    u.values = read_values(rt, v, u.type, u.components);
    u.ui_type = annotation_text(rt, v, "ui_type");
    u.label = annotation_text(rt, v, "ui_label");
    if (u.label.empty()) u.label = u.name;
    u.category = annotation_text(rt, v, "ui_category");
    u.tooltip = annotation_text(rt, v, "ui_tooltip");
    std::vector<char> items = annotation_raw(rt, v, "ui_items");
    u.items = model::split_items(items.data(), items.size());
    u.min = annotation_number(rt, v, "ui_min");
    u.max = annotation_number(rt, v, "ui_max");
    u.step = annotation_number(rt, v, "ui_step");
    return u;
}

// ---------------------------------------------------------------------------------------------
// Zustand
// ---------------------------------------------------------------------------------------------
std::mutex g_mutex;                          // schützt die folgenden Mengen (Ereignisse kommen aus beliebigen Threads)
std::set<uint64_t> g_dirty_uniforms;
std::set<uint64_t> g_dirty_techniques;
bool g_dirty_effects = false;
std::atomic<long long> g_autosave_due{0};

// zuletzt gemeldete Werte (JSON-Text) zur Unterdrückung von Doppelmeldungen; nur Render-Thread
std::unordered_map<std::string, std::string> g_last;
std::mutex g_preset_mutex;                   // schützt g_announced_preset
std::string g_announced_preset;
std::vector<std::string> g_presets;          // letzte Preset-Liste, nur Render-Thread

std::string reshade_version() {
    static std::string cached;
    if (!cached.empty()) return cached;
    HMODULE mods[1024];
    DWORD needed = 0;
    if (EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) {
        const size_t count = std::min<size_t>(needed / sizeof(HMODULE), std::size(mods));
        for (size_t i = 0; i < count; ++i) {
            if (!GetProcAddress(mods[i], "ReShadeRegisterAddon")) continue;
            wchar_t path[MAX_PATH * 2] = L"";
            if (!GetModuleFileNameW(mods[i], path, static_cast<DWORD>(std::size(path)))) continue;
            DWORD handle = 0;
            DWORD size = GetFileVersionInfoSizeW(path, &handle);
            if (!size) continue;
            std::vector<char> data(size);
            if (!GetFileVersionInfoW(path, 0, size, data.data())) continue;
            VS_FIXEDFILEINFO* info = nullptr;
            UINT len = 0;
            if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &len) || !info) continue;
            char v[64];
            snprintf(v, sizeof(v), "%u.%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                     HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
            cached = v;
            return cached;
        }
    }
    cached = "unknown";
    return cached;
}

std::string lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::vector<std::string> list_presets(const std::string& current) {
    std::vector<std::string> out;
    size_t pos = current.find_last_of("\\/");
    if (pos == std::string::npos) return out;
    const std::string dir = current.substr(0, pos + 1);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(widen(dir + "*.ini").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string name = narrow(fd.cFileName);
        if (!model::is_preset_file_name(name)) continue;
        const std::string full = dir + name;
        // ReShadePreset.ini ist nur die Standarddatei von ReShade; nur anbieten, wenn sie gerade aktiv ist
        if (lower_ascii(name) == "reshadepreset.ini" && lower_ascii(full) != lower_ascii(current)) continue;
        out.push_back(full);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    std::sort(out.begin(), out.end(), [&](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return out;
}

Value build_state(effect_runtime* rt) {
    Value s = Value::object();
    s["available"] = true;
    s["version"] = reshade_version();
    s["api_version"] = static_cast<int>(RESHADE_API_VERSION);
    const std::string preset = current_preset(rt);
    s["preset"] = preset;
    {
        std::lock_guard<std::mutex> lock(g_preset_mutex);
        g_announced_preset = preset;
    }
    g_presets = list_presets(preset);
    Value presets = Value::array();
    for (const auto& p : g_presets) presets.push_back(p);
    s["presets"] = presets;
    s["effects_enabled"] = rt->get_effects_state();

    g_last.clear();
    Value techniques = Value::array();
    rt->enumerate_techniques(nullptr, [&](effect_runtime* r, effect_technique t) {
        const std::string effect = get_effect(r, t);
        const std::string name = get_name(r, t);
        const bool enabled = r->get_technique_state(t);
        g_last["t:" + model::make_id(effect, name)] = enabled ? "true" : "false";
        techniques.push_back(model::technique_to_json(effect, name, enabled));
    });
    s["techniques"] = techniques;

    Value uniforms = Value::array();
    rt->enumerate_uniform_variables(nullptr, [&](effect_runtime* r, effect_uniform_variable v) {
        auto u = read_uniform(r, v);
        if (!u) return;
        Value j = model::uniform_to_json(*u);
        g_last["u:" + j.get("id").as_string()] = j.get("value").dump();
        uniforms.push_back(std::move(j));
    });
    s["uniforms"] = uniforms;
    return s;
}

// Direkt nach Start, Dateiwechsel oder Vollbildwechsel sind die Effekte kurz noch nicht geladen (0 Uniforms und
// 0 Techniken). Solche Zwischenstände werden nicht gemeldet, damit Entitäten in HA nicht verschwinden; erst wenn es
// nach 3 s noch leer ist, gilt es als echter Zustand (Preset ohne Effekte).
long long g_empty_since = 0;

void publish_snapshot(effect_runtime* rt) {
    Hub& h = hub();
    Value state = build_state(rt);
    if (state.get("uniforms").size() == 0 && state.get("techniques").size() == 0) {
        const long long now = now_ms();
        if (g_empty_since == 0) g_empty_since = now;
        if (now - g_empty_since < 3000) {
            h.request_snapshot();  // später noch einmal versuchen
            return;
        }
    } else {
        g_empty_since = 0;
    }
    h.set_reshade_state(state);
    h.send_snapshot();
    CB_INFO("Snapshot gesendet (%zu Uniforms, %zu Techniken, Preset '%s')", state.get("uniforms").size(),
            state.get("techniques").size(), state.get("preset").as_string().c_str());
}

// Presetwechsel melden (aus dem ReShade-Ereignis und nach dem Befehl; nur einmal je Wechsel)
void announce_preset(const std::string& path) {
    {
        std::lock_guard<std::mutex> lock(g_preset_mutex);
        if (g_announced_preset == path) return;
        g_announced_preset = path;
    }
    Value ev = Value::object();
    ev["preset"] = path;
    hub().send(protocol::make_event("reshade.preset", ev));
    hub().request_snapshot();
}

// ---------------------------------------------------------------------------------------------
// Befehle (Render-Thread)
// ---------------------------------------------------------------------------------------------
void schedule_autosave() {
    if (hub().settings.autosave_preset) g_autosave_due = now_ms() + hub().settings.autosave_delay_ms;
}

struct Handle {
    effect_uniform_variable v{};
    std::string effect, name;
    UniformType type = UniformType::Float;
    int components = 1;
};

std::optional<Handle> find_uniform(effect_runtime* rt, const std::string& id) {
    auto parts = model::split_id(id);
    if (!parts) return std::nullopt;
    Handle h;
    h.v = rt->find_uniform_variable(parts->first.c_str(), parts->second.c_str());
    if (h.v == 0) return std::nullopt;
    bool is_array = false;
    if (!uniform_type(rt, h.v, h.type, h.components, is_array) || is_array) return std::nullopt;
    h.effect = parts->first;
    h.name = parts->second;
    return h;
}

Result run_command(effect_runtime* rt, const protocol::Command& c) {
    const std::string& cmd = c.cmd;
    const Value& p = c.params;

    if (cmd == "reshade.set_uniform" || cmd == "reshade.reset_uniform") {
        auto id = protocol::get_string(p, "id");
        if (!id) return Result::failure(err::UnknownId);
        auto h = find_uniform(rt, *id);
        if (!h) return Result::failure(err::UnknownId);
        if (cmd == "reshade.set_uniform") {
            auto vals = model::coerce_value(h->type, h->components, p.get("value"));
            if (!vals) return Result::failure(err::InvalidValue);
            {
                const std::string ui_type = annotation_text(rt, h->v, "ui_type");
                std::vector<char> items = annotation_raw(rt, h->v, "ui_items");
                const size_t item_count = model::split_items(items.data(), items.size()).size();
                if (!model::within_bounds(ui_type, item_count, annotation_number(rt, h->v, "ui_min"),
                                          annotation_number(rt, h->v, "ui_max"), *vals))
                    return Result::failure(err::InvalidValue);
            }
            write_values(rt, h->v, h->type, *vals);
        } else {
            rt->reset_uniform_value(h->v);
        }
        schedule_autosave();
        Value v = model::value_to_json(h->type, read_values(rt, h->v, h->type, h->components));
        g_last["u:" + *id] = v.dump();
        // Ereignis mit dem tatsächlichen Wert (die Rückmeldung bestimmt, was in HA steht)
        Value ev = Value::object();
        ev["id"] = *id;
        ev["value"] = v;
        hub().send(protocol::make_event("reshade.uniform", ev));
        return Result::success(v);
    }

    if (cmd == "reshade.set_technique") {
        auto id = protocol::get_string(p, "id");
        auto enabled = protocol::get_bool(p, "enabled");
        auto parts = id ? model::split_id(*id) : std::nullopt;
        if (!parts) return Result::failure(err::UnknownId);
        if (!enabled) return Result::failure(err::InvalidValue);
        effect_technique t = rt->find_technique(parts->first.c_str(), parts->second.c_str());
        if (t == 0) return Result::failure(err::UnknownId);
        rt->set_technique_state(t, *enabled);
        schedule_autosave();
        const bool now = rt->get_technique_state(t);
        g_last["t:" + *id] = now ? "true" : "false";
        Value ev = Value::object();
        ev["id"] = *id;
        ev["enabled"] = now;
        hub().send(protocol::make_event("reshade.technique", ev));
        return Result::success(now);
    }

    if (cmd == "reshade.set_effects") {
        auto enabled = protocol::get_bool(p, "enabled");
        if (!enabled) return Result::failure(err::InvalidValue);
        rt->set_effects_state(*enabled);
        const bool now = rt->get_effects_state();
        Value ev = Value::object();
        ev["enabled"] = now;
        hub().send(protocol::make_event("reshade.effects", ev));
        return Result::success(now);
    }

    if (cmd == "reshade.set_preset") {
        auto arg = protocol::get_string(p, "preset");
        if (!arg) return Result::failure(err::InvalidValue);
        g_presets = list_presets(current_preset(rt));
        auto path = model::resolve_preset(*arg, g_presets);
        if (!path) return Result::failure(err::InvalidValue);
        // ReShade speichert vorher das alte Preset mit allen Änderungen (gewollt, siehe ARCHITECTURE.md).
        rt->set_current_preset_path(path->c_str());
        g_autosave_due = 0;
        const std::string now = current_preset(rt);
        announce_preset(now);
        if (model::resolve_preset(now, {*path}) != *path) {
            CB_WARN("Presetwechsel auf '%s' gemeldet, aktuell aber '%s'", path->c_str(), now.c_str());
            return Result::failure(err::Failed);
        }
        return Result::success(now);
    }

    if (cmd == "reshade.save_preset") {
        rt->save_current_preset();
        g_autosave_due = 0;
        return Result::success();
    }

    return Result::failure(err::UnknownCmd);
}

// Änderungen aus der ReShade-Oberfläche: gesammelte Handles auslesen und als Ereignisse senden.
void flush_dirty(effect_runtime* rt) {
    std::set<uint64_t> uniforms, techniques;
    bool effects = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_dirty_uniforms.empty() && g_dirty_techniques.empty() && !g_dirty_effects) return;
        uniforms.swap(g_dirty_uniforms);
        techniques.swap(g_dirty_techniques);
        effects = g_dirty_effects;
        g_dirty_effects = false;
    }
    Hub& h = hub();
    if (uniforms.size() > 32 || techniques.size() > 32) {
        h.request_snapshot();  // Presetwechsel o. Ä.: ein Snapshot ist günstiger als viele Ereignisse
        return;
    }
    for (uint64_t handle : uniforms) {
        effect_uniform_variable v{handle};
        bool is_array = false;
        UniformType type = UniformType::Float;
        int comps = 1;
        if (!uniform_type(rt, v, type, comps, is_array) || is_array) continue;
        if (!annotation_raw(rt, v, "source").empty()) continue;
        const std::string id = model::make_id(get_effect(rt, v), get_name(rt, v));
        Value val = model::value_to_json(type, read_values(rt, v, type, comps));
        const std::string text = val.dump();
        auto it = g_last.find("u:" + id);
        if (it != g_last.end() && it->second == text) continue;
        g_last["u:" + id] = text;
        Value ev = Value::object();
        ev["id"] = id;
        ev["value"] = val;
        h.send(protocol::make_event("reshade.uniform", ev));
    }
    for (uint64_t handle : techniques) {
        effect_technique t{handle};
        const std::string id = model::make_id(get_effect(rt, t), get_name(rt, t));
        const bool enabled = rt->get_technique_state(t);
        const std::string text = enabled ? "true" : "false";
        auto it = g_last.find("t:" + id);
        if (it != g_last.end() && it->second == text) continue;
        g_last["t:" + id] = text;
        Value ev = Value::object();
        ev["id"] = id;
        ev["enabled"] = enabled;
        h.send(protocol::make_event("reshade.technique", ev));
    }
    if (effects) {
        Value ev = Value::object();
        ev["enabled"] = rt->get_effects_state();
        h.send(protocol::make_event("reshade.effects", ev));
    }
}

// ---------------------------------------------------------------------------------------------
// ReShade-Ereignisse
// ---------------------------------------------------------------------------------------------
void on_present(effect_runtime* rt) {
    Hub& h = hub();
    if (!is_madvr_runtime(rt)) return;
    h.touch_present();
    // Billiger Vorabtest: nur arbeiten, wenn es etwas zu tun gibt oder Änderungen vorliegen.
    const bool work = h.reshade_work.load();
    bool dirty = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        dirty = !g_dirty_uniforms.empty() || !g_dirty_techniques.empty() || g_dirty_effects;
    }
    const long long due = g_autosave_due.load();
    if (!work && !dirty && due == 0) return;

    try {
        if (work) {
            h.reshade_work = false;
            for (const protocol::Command& c : h.reshade_queue.drain()) {
                Result r;
                try {
                    r = run_command(rt, c);
                } catch (const std::exception& e) {
                    CB_ERROR("Befehl %s fehlgeschlagen: %s", c.cmd.c_str(), e.what());
                    r = Result::failure(err::Failed);
                } catch (...) {
                    CB_ERROR("Befehl %s fehlgeschlagen (unbekannter Fehler)", c.cmd.c_str());
                    r = Result::failure(err::Failed);
                }
                h.ack(c.req, r);
            }
            if (h.take_snapshot_request()) publish_snapshot(rt);
        }
        flush_dirty(rt);
        if (due != 0 && now_ms() >= due) {
            g_autosave_due = 0;
            rt->save_current_preset();
            CB_DEBUG("Preset gespeichert");
        }
    } catch (const std::exception& e) {
        CB_ERROR("reshade_present: %s", e.what());
    } catch (...) {
        CB_ERROR("reshade_present: unbekannter Fehler");
    }
}

bool on_set_uniform_value(effect_runtime* rt, effect_uniform_variable v, const void*, size_t) {
    try {
        if (!is_madvr_runtime(rt)) return false;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_dirty_uniforms.insert(v.handle);
    } catch (...) {
    }
    return false;  // nie blockieren
}

bool on_set_technique_state(effect_runtime* rt, effect_technique t, bool) {
    try {
        if (!is_madvr_runtime(rt)) return false;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_dirty_techniques.insert(t.handle);
    } catch (...) {
    }
    return false;
}

bool on_set_effects_state(effect_runtime* rt, bool) {
    try {
        if (!is_madvr_runtime(rt)) return false;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_dirty_effects = true;
    } catch (...) {
    }
    return false;
}

void clear_dirty() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_dirty_uniforms.clear();
    g_dirty_techniques.clear();
}

void on_set_current_preset_path(effect_runtime* rt, const char* path) {
    try {
        if (!is_madvr_runtime(rt)) return;
        clear_dirty();  // alle Werte haben sich geändert, der Snapshot ersetzt Einzelmeldungen
        g_autosave_due = 0;
        announce_preset(path ? path : "");
    } catch (...) {
    }
}

void on_reloaded_effects(effect_runtime* rt) {
    try {
        if (!is_madvr_runtime(rt)) return;
        clear_dirty();  // Handles sind jetzt ungültig
        hub().request_snapshot();
    } catch (...) {
    }
}

}  // namespace

void register_events() {
    reshade::register_event<reshade::addon_event::reshade_present>(on_present);
    reshade::register_event<reshade::addon_event::reshade_set_uniform_value>(on_set_uniform_value);
    reshade::register_event<reshade::addon_event::reshade_set_technique_state>(on_set_technique_state);
    reshade::register_event<reshade::addon_event::reshade_set_effects_state>(on_set_effects_state);
    reshade::register_event<reshade::addon_event::reshade_set_current_preset_path>(on_set_current_preset_path);
    reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(on_reloaded_effects);
}

}  // namespace cinebridge::reshade_host
