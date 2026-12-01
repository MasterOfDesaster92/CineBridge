#include "hub.hpp"

#include <windows.h>

namespace cinebridge {

namespace {
long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

Hub& hub() {
    static Hub* instance = new Hub();  // bewusst nie freigegeben
    return *instance;
}

void Hub::send(const std::string& line) {
    if (sender_ && pipe_connected.load()) sender_(line);
}

void Hub::set_reshade_state(json::Value v) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    reshade_state_ = std::move(v);
}
void Hub::set_madvr_state(json::Value v) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    madvr_state_ = std::move(v);
}
json::Value Hub::reshade_state() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (!reshade_state_.is_null()) return reshade_state_;
    json::Value v = json::Value::object();
    v["available"] = false;
    return v;
}
json::Value Hub::madvr_state() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (!madvr_state_.is_null()) return madvr_state_;
    json::Value v = json::Value::object();
    v["available"] = false;
    return v;
}

void Hub::touch_present() { last_present_ms_ = now_ms(); }
bool Hub::present_recent(std::chrono::milliseconds within) const {
    const long long t = last_present_ms_.load();
    return t != 0 && now_ms() - t <= within.count();
}

void Hub::request_snapshot() {
    snapshot_requested_at_ = now_ms();
    snapshot_requested_ = true;
    reshade_work = true;
}
bool Hub::take_snapshot_request() { return snapshot_requested_.exchange(false); }
bool Hub::snapshot_overdue(std::chrono::milliseconds fallback_after) const {
    return snapshot_requested_.load() && now_ms() - snapshot_requested_at_.load() >= fallback_after.count();
}
void Hub::send_snapshot() {
    // Ohne aktuelle Frames (keine Datei geöffnet) sind die zwischengespeicherten ReShade-Werte veraltet.
    json::Value reshade = present_recent(std::chrono::milliseconds(3000)) ? reshade_state() : json::Value();
    if (reshade.is_null()) {
        reshade = json::Value::object();
        reshade["available"] = false;
    }
    send(protocol::make_snapshot(std::move(reshade), madvr_state()));
}

void load_settings(Settings& s, const std::wstring& ini) {
    const wchar_t* sec = L"cinebridge";
    wchar_t buf[256] = L"";
    GetPrivateProfileStringW(sec, L"pipe", s.pipe_name.c_str(), buf, 256, ini.c_str());
    if (buf[0] != L'\0') s.pipe_name = buf;
    auto geti = [&](const wchar_t* key, int def, int lo, int hi) {
        int v = static_cast<int>(GetPrivateProfileIntW(sec, key, static_cast<UINT>(def), ini.c_str()));
        return v < lo ? lo : (v > hi ? hi : v);
    };
    s.autosave_preset = geti(L"autosave", s.autosave_preset ? 1 : 0, 0, 1) != 0;
    s.autosave_delay_ms = geti(L"autosave_delay_ms", s.autosave_delay_ms, 100, 60000);
    s.madvr_poll_ms = geti(L"madvr_poll_ms", s.madvr_poll_ms, 500, 60000);
    s.command_timeout_ms = geti(L"command_timeout_ms", s.command_timeout_ms, 500, 30000);
    s.log_level = geti(L"log_level", s.log_level, 0, 3);
}

}  // namespace cinebridge
