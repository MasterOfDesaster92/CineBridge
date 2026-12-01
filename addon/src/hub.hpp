// CineBridge Add-on – gemeinsamer Zustand der Threads (Pipe, Render-Thread, COM-Thread).
// Der Hub wird absichtlich nie zerstört (kein Aufräumen beim Prozessende, Threads laufen bis zuletzt).
#pragma once

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>

#include "command_queue.hpp"
#include "json.hpp"
#include "protocol.hpp"

namespace cinebridge {

struct Settings {
    std::wstring pipe_name = L"\\\\.\\pipe\\cinebridge";
    bool autosave_preset = true;        // Änderungen aus HA nach kurzer Ruhezeit im Preset speichern
    int autosave_delay_ms = 1000;
    int madvr_poll_ms = 2000;
    int command_timeout_ms = 2000;
    int log_level = 1;                  // 0 Debug, 1 Info, 2 Warn, 3 Error
};

class Hub {
public:
    Settings settings;

    // Befehle: Pipe-Thread → Render-Thread (reshade.*) bzw. COM-Thread (madvr.*)
    CommandQueue<protocol::Command> reshade_queue{256};
    CommandQueue<protocol::Command> madvr_queue{256};

    // Wird gesetzt, wenn der Render-Thread etwas zu tun hat (Befehle oder Snapshot-Anforderung).
    std::atomic<bool> reshade_work{false};

    std::atomic<bool> pipe_connected{false};

    // Zeitpunkt des letzten Frames der madVR-Runtime (ohne geöffnete Datei gibt es keine)
    void touch_present();
    bool present_recent(std::chrono::milliseconds within) const;

    // Ausgang zum Companion (setzt Pipe-Client). Nachrichten werden verworfen, solange keine Verbindung besteht.
    void send(const std::string& line);
    void set_sender(void (*fn)(const std::string&)) { sender_ = fn; }

    // Zwischenspeicher der letzten Teilzustände (für Snapshot und Fallback-Snapshot)
    void set_reshade_state(json::Value v);
    void set_madvr_state(json::Value v);
    json::Value reshade_state() const;
    json::Value madvr_state() const;

    // Snapshot anfordern; der Render-Thread baut ihn beim nächsten Frame. Fehlt der Frame, sendet der Pipe-Thread
    // nach `fallback_after` einen Snapshot aus dem Zwischenspeicher.
    void request_snapshot();
    bool take_snapshot_request();  // true = es war angefordert (setzt zurück)
    bool snapshot_overdue(std::chrono::milliseconds fallback_after) const;
    void send_snapshot();          // aus den Zwischenspeichern

    void ack(int64_t req, const protocol::Result& r) { send(protocol::make_ack(req, r)); }

private:
    void (*sender_)(const std::string&) = nullptr;
    mutable std::mutex state_mutex_;
    json::Value reshade_state_;
    json::Value madvr_state_;
    std::atomic<bool> snapshot_requested_{false};
    std::atomic<long long> snapshot_requested_at_{0};  // steady_clock, ms
    std::atomic<long long> last_present_ms_{0};
};

Hub& hub();

// Einstellungen aus `cinebridge.ini` neben dem Add-on laden (fehlende Datei = Standardwerte).
void load_settings(Settings& s, const std::wstring& ini_path);

}  // namespace cinebridge
