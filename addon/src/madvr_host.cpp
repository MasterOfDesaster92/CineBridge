#include "madvr_host.hpp"

#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <dshow.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cwctype>
#include <string>
#include <vector>

#include "hub.hpp"
#include "log.hpp"
#include "madvr_interfaces.h"
#include "madvr_plan.hpp"
#include "protocol.hpp"
#include "winutil.hpp"

namespace cinebridge::madvr_host {

namespace {

using json::Value;
using protocol::Result;
namespace err = protocol::err;
using madvr::IMadVRCommand;
using madvr::IMadVRInfo;
using madvr::IMadVRSettings2;
using madvr::IMadVRTextOsd;

std::atomic<bool> g_stop{false};
std::atomic<bool> g_started{false};

// ---------------------------------------------------------------------------------------------
// Minimaler COM-Zeiger
// ---------------------------------------------------------------------------------------------
template <typename T>
class Com {
public:
    Com() = default;
    explicit Com(T* p) : p_(p) {}
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    Com(Com&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    ~Com() { reset(); }
    void reset() {
        if (p_) p_->Release();
        p_ = nullptr;
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** put() {
        reset();
        return &p_;
    }

private:
    T* p_ = nullptr;
};

template <typename T>
Com<T> query(IUnknown* u) {
    Com<T> out;
    if (u) u->QueryInterface(__uuidof(T), reinterpret_cast<void**>(out.put()));
    return out;
}

// ---------------------------------------------------------------------------------------------
// madVR-Filter über die ROT finden. Die Referenz wird nur für die Dauer einer Operation gehalten,
// damit MPC-HC den Graphen beim Dateiwechsel/Beenden normal abbauen kann.
// ---------------------------------------------------------------------------------------------
std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

Com<IBaseFilter> find_madvr_filter() {
    Com<IRunningObjectTable> rot;
    if (FAILED(GetRunningObjectTable(0, rot.put()))) return {};
    Com<IEnumMoniker> en;
    if (FAILED(rot->EnumRunning(en.put()))) return {};

    wchar_t pid_text[32];
    swprintf(pid_text, std::size(pid_text), L"pid %08x", GetCurrentProcessId());
    const std::wstring want_pid = pid_text;

    IMoniker* raw = nullptr;
    while (en->Next(1, &raw, nullptr) == S_OK) {
        Com<IMoniker> m(raw);
        Com<IBindCtx> ctx;
        CreateBindCtx(0, ctx.put());
        LPOLESTR name = nullptr;
        if (!ctx || FAILED(m->GetDisplayName(ctx.get(), nullptr, &name)) || !name) continue;
        const std::wstring lname = lower(name);
        CoTaskMemFree(name);
        if (lname.find(L"filtergraph") == std::wstring::npos) continue;
        if (lname.find(want_pid) == std::wstring::npos) continue;  // nur Graphen des eigenen Prozesses

        Com<IUnknown> obj;
        if (FAILED(rot->GetObject(m.get(), obj.put()))) continue;
        Com<IFilterGraph> graph = query<IFilterGraph>(obj.get());
        if (!graph) continue;
        Com<IEnumFilters> filters;
        if (FAILED(graph->EnumFilters(filters.put()))) continue;
        IBaseFilter* f = nullptr;
        while (filters->Next(1, &f, nullptr) == S_OK) {
            Com<IBaseFilter> filter(f);
            CLSID id = {};
            if (SUCCEEDED(filter->GetClassID(&id)) && id == CLSID_madVR) {
                // Filter, der aus dem Graphen entfernt wurde, hat keinen Graphen mehr
                FILTER_INFO fi = {};
                if (SUCCEEDED(filter->QueryFilterInfo(&fi))) {
                    const bool in_graph = fi.pGraph != nullptr;
                    if (fi.pGraph) fi.pGraph->Release();
                    if (!in_graph) continue;
                }
                return filter;
            }
        }
    }
    return {};
}

// ---------------------------------------------------------------------------------------------
// Info
// ---------------------------------------------------------------------------------------------
Value size_json(IMadVRInfo* i, const char* field) {
    SIZE s = {};
    if (FAILED(i->GetSize(field, &s))) return Value();
    Value a = Value::array();
    a.push_back(static_cast<int>(s.cx));
    a.push_back(static_cast<int>(s.cy));
    return a;
}
Value rect_json(IMadVRInfo* i, const char* field) {
    RECT r = {};
    if (FAILED(i->GetRect(field, &r))) return Value();
    Value a = Value::array();
    a.push_back(static_cast<int>(r.left));
    a.push_back(static_cast<int>(r.top));
    a.push_back(static_cast<int>(r.right));
    a.push_back(static_cast<int>(r.bottom));
    return a;
}
Value bool_json(IMadVRInfo* i, const char* field) {
    bool b = false;
    if (FAILED(i->GetBool(field, &b))) return Value();
    return Value(b);
}
Value string_json(IMadVRInfo* i, const char* field) {
    LPWSTR s = nullptr;
    int chars = 0;
    if (FAILED(i->GetString(field, &s, &chars)) || !s) return Value();
    Value v(narrow(s));
    LocalFree(s);
    return v;
}

Value read_info(IMadVRInfo* i) {
    Value o = Value::object();
    o["original_video_size"] = size_json(i, "originalVideoSize");
    o["ar_adjusted_video_size"] = size_json(i, "arAdjustedVideoSize");
    o["video_crop_rect"] = rect_json(i, "videoCropRect");
    o["video_output_rect"] = rect_json(i, "videoOutputRect");
    o["cropped_video_output_rect"] = rect_json(i, "croppedVideoOutputRect");
    ULONGLONG frame = 0;
    if (SUCCEEDED(i->GetUlonglong("frameRate", &frame)) && frame > 0)
        o["frame_rate"] = std::round(10000000.0 / static_cast<double>(frame) * 1000.0) / 1000.0;
    else
        o["frame_rate"] = Value();
    double refresh = 0;
    o["refresh_rate"] = SUCCEEDED(i->GetDouble("refreshRate", &refresh)) && refresh > 0 ? Value(refresh) : Value();
    o["display_mode_size"] = size_json(i, "displayModeSize");
    o["yuv_matrix"] = string_json(i, "yuvMatrix");
    o["hdr_output"] = bool_json(i, "hdrOutput");
    o["exclusive_mode_active"] = bool_json(i, "exclusiveModeActive");
    int rotation = 0;
    o["rotation"] = SUCCEEDED(i->GetInt("rotation", &rotation)) ? Value(rotation) : Value();
    return o;
}

// ---------------------------------------------------------------------------------------------
// Profile
// ---------------------------------------------------------------------------------------------
struct Group {
    std::wstring path;                  // z. B. "processing\Profile Group 1"
    std::vector<std::wstring> profiles;
};

bool enum_name(IMadVRSettings2* s, bool groups, const std::wstring& path, int index, std::wstring& out) {
    wchar_t name[512] = L"";
    int len = 512;
    BOOL ok = groups ? s->SettingsEnumProfileGroups(path.c_str(), index, name, &len)
                     : s->SettingsEnumProfiles(path.c_str(), index, name, &len);
    if (!ok) return false;
    out = name;
    return true;
}

void walk_groups(IMadVRSettings2* s, const std::wstring& folder, int depth, std::vector<Group>& out) {
    for (int g = 0; g < 64; ++g) {
        std::wstring group;
        if (!enum_name(s, true, folder, g, group)) break;
        Group info;
        info.path = folder + L"\\" + group;
        for (int p = 0; p < 128; ++p) {
            std::wstring profile;
            if (!enum_name(s, false, info.path, p, profile)) break;
            info.profiles.push_back(profile);
        }
        out.push_back(std::move(info));
    }
    if (depth >= 4) return;
    for (int i = 0; i < 128; ++i) {
        wchar_t id[256] = L"", name[256] = L"", type[256] = L"";
        int il = 256, nl = 256, tl = 256;
        if (!s->SettingsEnumFolders(folder.c_str(), i, id, name, type, &il, &nl, &tl)) break;
        walk_groups(s, folder + L"\\" + id, depth + 1, out);
    }
}

// Die Aufzählung beginnt nicht bei "" (liefert FALSE, Fehler 2, siehe spikes/logs/madvr_probe.log),
// sondern bei den bekannten Wurzelordnern.
void walk_all_groups(IMadVRSettings2* s, std::vector<Group>& out) {
    static const wchar_t* const kRoots[] = {L"processing", L"scalingParent", L"rendering", L"devices", L"ui"};
    for (const wchar_t* root : kRoots) walk_groups(s, root, 0, out);
}

std::vector<Group> g_groups;          // nur COM-Thread
LONGLONG g_groups_revision = -1;

void refresh_groups(IMadVRSettings2* s, bool force) {
    LONGLONG rev = 0;
    s->SettingsGetRevision(&rev);
    if (!force && !g_groups.empty() && rev == g_groups_revision) return;
    std::vector<Group> groups;
    walk_all_groups(s, groups);
    g_groups = std::move(groups);
    g_groups_revision = rev;
}

struct GroupState {
    std::string path;
    std::string active;  // leer = keins aktiv
    bool autoselect = false;
    Value profiles = Value::array();
};

GroupState group_state(IMadVRSettings2* s, const Group& g) {
    GroupState st;
    st.path = narrow(g.path);
    st.autoselect = s->SettingsIsProfileAutoselected(g.path.c_str()) != FALSE;
    for (const auto& p : g.profiles) {
        st.profiles.push_back(narrow(p));
        if (st.active.empty() && s->SettingsIsProfileActive(g.path.c_str(), p.c_str())) st.active = narrow(p);
    }
    return st;
}

Value group_json(const GroupState& st) {
    Value o = Value::object();
    o["path"] = st.path;
    o["profiles"] = st.profiles;
    o["active"] = st.active.empty() ? Value() : Value(st.active);
    o["autoselect"] = st.autoselect;
    return o;
}

// Gruppe über Pfad oder (eindeutigen) letzten Pfadteil finden.
const Group* find_group(const std::string& ref) {
    const std::wstring w = lower(widen(ref));
    for (const auto& g : g_groups)
        if (lower(g.path) == w) return &g;
    const Group* found = nullptr;
    for (const auto& g : g_groups) {
        size_t pos = g.path.find_last_of(L'\\');
        const std::wstring last = pos == std::wstring::npos ? g.path : g.path.substr(pos + 1);
        if (lower(last) == w) {
            if (found) return nullptr;  // mehrdeutig
            found = &g;
        }
    }
    return found;
}

// ---------------------------------------------------------------------------------------------
// Zustand / Abfrage
// ---------------------------------------------------------------------------------------------
Value g_zoom = [] {
    Value z = Value::object();
    z["mode"] = Value();
    z["factor_x"] = 1.0;
    z["factor_y"] = 1.0;
    return z;
}();

bool g_available = false;
bool g_have_first_poll = false;
Value g_last_info;
std::vector<GroupState> g_last_groups;

Value build_state(const std::string& version, const std::vector<GroupState>& groups, const Value& info) {
    Value s = Value::object();
    s["available"] = true;
    s["version"] = version;
    Value arr = Value::array();
    for (const auto& g : groups) arr.push_back(group_json(g));
    s["profile_groups"] = arr;
    s["info"] = info;
    s["zoom"] = g_zoom;
    return s;
}

void set_unavailable() {
    Value s = Value::object();
    s["available"] = false;
    hub().set_madvr_state(s);
    g_last_groups.clear();
    g_groups.clear();
    g_groups_revision = -1;
    g_last_info = Value();
}

void send_profile_event(const GroupState& st) {
    Value ev = Value::object();
    ev["group"] = st.path;
    ev["active"] = st.active.empty() ? Value() : Value(st.active);
    ev["autoselect"] = st.autoselect;
    hub().send(protocol::make_event("madvr.profile", ev));
}

// Eine Abfragerunde: Verfügbarkeit, Info, Profile; Änderungen als Ereignisse. Zwischenspeicher für Snapshots.
void poll() {
    Hub& h = hub();
    Com<IBaseFilter> filter = find_madvr_filter();
    Com<IMadVRInfo> info = query<IMadVRInfo>(filter.get());
    Com<IMadVRSettings2> settings = query<IMadVRSettings2>(filter.get());
    const bool available = info && settings;

    if (available != g_available || !g_have_first_poll) {
        const bool changed = g_available != available;
        g_available = available;
        g_have_first_poll = true;
        if (changed) {
            CB_INFO("madVR %s", available ? "gefunden" : "nicht mehr verfügbar");
            Value ev = Value::object();
            ev["available"] = available;
            h.send(protocol::make_event("madvr.available", ev));
        }
    }
    if (!available) {
        set_unavailable();
        return;
    }

    refresh_groups(settings.get(), false);
    std::vector<GroupState> groups;
    for (const auto& g : g_groups) groups.push_back(group_state(settings.get(), g));

    const Value cur_info = read_info(info.get());
    if (cur_info != g_last_info) {
        g_last_info = cur_info;
        Value ev = Value::object();
        ev["info"] = cur_info;
        h.send(protocol::make_event("madvr.info", ev));
    }
    for (const auto& st : groups) {
        auto it = std::find_if(g_last_groups.begin(), g_last_groups.end(), [&](const GroupState& o) { return o.path == st.path; });
        if (it != g_last_groups.end() && (it->active != st.active || it->autoselect != st.autoselect)) send_profile_event(st);
    }
    g_last_groups = groups;

    Value version = string_json(info.get(), "version");
    h.set_madvr_state(build_state(version.is_string() ? version.as_string() : std::string(), groups, cur_info));
}

// ---------------------------------------------------------------------------------------------
// Befehle
// ---------------------------------------------------------------------------------------------
Result cmd_profile(const protocol::Command& c, bool activate) {
    Com<IBaseFilter> filter = find_madvr_filter();
    Com<IMadVRSettings2> s = query<IMadVRSettings2>(filter.get());
    if (!s) return Result::failure(err::NotAvailable);
    refresh_groups(s.get(), g_groups.empty());

    auto group_ref = protocol::get_string(c.params, "group");
    if (!group_ref) return Result::failure(err::UnknownId);
    const Group* g = find_group(*group_ref);
    if (!g) {
        refresh_groups(s.get(), true);  // Einstellungen könnten sich geändert haben
        g = find_group(*group_ref);
        if (!g) return Result::failure(err::UnknownId);
    }
    if (activate) {
        auto profile = protocol::get_string(c.params, "profile");
        if (!profile) return Result::failure(err::UnknownId);
        const std::wstring wp = widen(*profile);
        auto it = std::find_if(g->profiles.begin(), g->profiles.end(), [&](const std::wstring& x) { return lower(x) == lower(wp); });
        if (it == g->profiles.end()) return Result::failure(err::UnknownId);
        if (!s->SettingsActivateProfile(g->path.c_str(), it->c_str())) {
            CB_WARN("SettingsActivateProfile('%s','%s') fehlgeschlagen (%lu)", narrow(g->path).c_str(), narrow(*it).c_str(), GetLastError());
            return Result::failure(err::Failed);
        }
    } else if (!s->SettingsAutoselectProfile(g->path.c_str())) {
        CB_WARN("SettingsAutoselectProfile('%s') fehlgeschlagen (%lu)", narrow(g->path).c_str(), GetLastError());
        return Result::failure(err::Failed);
    }
    GroupState st = group_state(s.get(), *g);  // tatsächlichen Zustand zurücklesen
    // Zwischenspeicher angleichen, damit die nächste Abfragerunde dieselbe Änderung nicht noch einmal meldet
    auto known = std::find_if(g_last_groups.begin(), g_last_groups.end(), [&](const GroupState& o) { return o.path == st.path; });
    if (known != g_last_groups.end()) {
        known->active = st.active;
        known->autoselect = st.autoselect;
    }
    send_profile_event(st);
    return Result::success(group_json(st));
}

Result cmd_zoom(const protocol::Command& c) {
    auto ops = madvr_plan::plan_zoom(c.params);
    if (!ops) return Result::failure(err::InvalidValue);
    Com<IBaseFilter> filter = find_madvr_filter();
    Com<IMadVRCommand> cmd = query<IMadVRCommand>(filter.get());
    if (!cmd) return Result::failure(err::NotAvailable);
    for (const auto& op : *ops) {
        HRESULT hr;
        if (op.kind == madvr_plan::Op::Kind::Double) {
            hr = cmd->SendCommandDouble(op.command.c_str(), op.number);
        } else {
            std::wstring w = widen(op.text);
            hr = cmd->SendCommandString(op.command.c_str(), w.data());
        }
        if (FAILED(hr)) {
            CB_WARN("madVR-Befehl %s fehlgeschlagen: 0x%08lX", op.command.c_str(), static_cast<unsigned long>(hr));
            return Result::failure(err::Failed);
        }
        if (op.command == "setZoomMode") {
            g_zoom["mode"] = op.text;
            g_zoom["factor_x"] = 1.0;  // madVR setzt die Faktoren beim Moduswechsel zurück (HTPC-Test)
            g_zoom["factor_y"] = 1.0;
        }
        else if (op.command == "setZoomFactorX") g_zoom["factor_x"] = op.number;
        else if (op.command == "setZoomFactorY") g_zoom["factor_y"] = op.number;
    }
    cmd->SendCommand("redraw");
    return Result::success(g_zoom);
}

Result cmd_osd(const protocol::Command& c) {
    auto text = protocol::get_string(c.params, "text");
    if (!text || text->empty() || text->size() > 1000) return Result::failure(err::InvalidValue);
    double ms = protocol::get_number(c.params, "ms").value_or(3000.0);
    if (!(ms >= 1 && ms <= 60000)) return Result::failure(err::InvalidValue);
    Com<IBaseFilter> filter = find_madvr_filter();
    Com<IMadVRTextOsd> osd = query<IMadVRTextOsd>(filter.get());
    if (!osd) return Result::failure(err::NotAvailable);
    const std::wstring w = widen(*text);
    HRESULT hr = osd->OsdDisplayMessage(w.c_str(), static_cast<DWORD>(ms));
    if (FAILED(hr)) {
        CB_WARN("OsdDisplayMessage fehlgeschlagen: 0x%08lX", static_cast<unsigned long>(hr));
        return Result::failure(err::Failed);
    }
    return Result::success();
}

Result run_command(const protocol::Command& c) {
    if (c.cmd == "madvr.activate_profile") return cmd_profile(c, true);
    if (c.cmd == "madvr.autoselect_profile") return cmd_profile(c, false);
    if (c.cmd == "madvr.set_zoom") return cmd_zoom(c);
    if (c.cmd == "madvr.osd_message") return cmd_osd(c);
    return Result::failure(err::UnknownCmd);
}

DWORD WINAPI thread_main(void*) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CB_INFO("madVR-Thread gestartet (COM 0x%08lX)", static_cast<unsigned long>(co));
    auto last_poll = std::chrono::steady_clock::time_point{};
    while (!g_stop.load()) {
        Sleep(50);
        Hub& h = hub();
        try {
            for (const protocol::Command& c : h.madvr_queue.drain()) {
                Result r;
                try {
                    r = run_command(c);
                } catch (const std::exception& e) {
                    CB_ERROR("Befehl %s fehlgeschlagen: %s", c.cmd.c_str(), e.what());
                    r = Result::failure(err::Failed);
                } catch (...) {
                    CB_ERROR("Befehl %s fehlgeschlagen (unbekannter Fehler)", c.cmd.c_str());
                    r = Result::failure(err::Failed);
                }
                h.ack(c.req, r);
                last_poll = {};  // danach sofort neu abfragen (Ereignisse, Zwischenspeicher)
            }
            const auto now = std::chrono::steady_clock::now();
            if (now - last_poll >= std::chrono::milliseconds(h.settings.madvr_poll_ms)) {
                last_poll = now;
                poll();
            }
        } catch (const std::exception& e) {
            CB_ERROR("madVR-Thread: %s", e.what());
        } catch (...) {
            CB_ERROR("madVR-Thread: unbekannter Fehler");
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

}  // namespace

void start() {
    if (g_started.exchange(true)) return;
    HANDLE t = CreateThread(nullptr, 0, thread_main, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    else CB_ERROR("madVR-Thread konnte nicht gestartet werden (%lu)", GetLastError());
}

void request_stop() { g_stop = true; }

}  // namespace cinebridge::madvr_host
