#include "pipe_client.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>

#include "hub.hpp"
#include "log.hpp"
#include "protocol.hpp"

namespace cinebridge::pipe {

namespace {

using namespace std::chrono_literals;

constexpr size_t kMaxOutQueue = 2000;
constexpr size_t kMaxLineBytes = 1024 * 1024;
constexpr DWORD kWriteTimeoutMs = 2000;
constexpr DWORD kReconnectMs = 2000;

std::atomic<bool> g_stop{false};
std::atomic<bool> g_started{false};
std::string g_version;
HANDLE g_wake = nullptr;  // Auto-Reset-Event: es gibt Ausgangsdaten
std::mutex g_out_mutex;
std::deque<std::string> g_out;
std::atomic<unsigned long long> g_dropped{0};

std::string exe_name() {
    wchar_t buf[MAX_PATH * 2] = L"";
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring p(buf, n);
    size_t pos = p.find_last_of(L"\\/");
    std::wstring name = pos == std::wstring::npos ? p : p.substr(pos + 1);
    if (name.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, name.c_str(), static_cast<int>(name.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name.c_str(), static_cast<int>(name.size()), s.data(), len, nullptr, nullptr);
    return s;
}

// Wartet kurz, bricht bei Stopp ab.
void interruptible_sleep(DWORD ms) {
    for (DWORD waited = 0; waited < ms && !g_stop.load(); waited += 100) Sleep(100);
}

// Schreibt eine Zeile (inkl. '\n'). false = Verbindung unbrauchbar.
bool write_all(HANDLE pipe, OVERLAPPED& ov, const std::string& line) {
    std::string data = line;
    data += '\n';
    size_t offset = 0;
    while (offset < data.size()) {
        ResetEvent(ov.hEvent);
        ov.Offset = ov.OffsetHigh = 0;
        DWORD written = 0;
        if (!WriteFile(pipe, data.data() + offset, static_cast<DWORD>(data.size() - offset), &written, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            if (WaitForSingleObject(ov.hEvent, kWriteTimeoutMs) != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &ov);
                GetOverlappedResult(pipe, &ov, &written, TRUE);
                CB_WARN("Pipe: Schreiben nach %lu ms abgebrochen", kWriteTimeoutMs);
                return false;
            }
            if (!GetOverlappedResult(pipe, &ov, &written, FALSE)) return false;
        }
        if (written == 0) return false;
        offset += written;
    }
    return true;
}

bool flush_out(HANDLE pipe, OVERLAPPED& ov) {
    for (;;) {
        std::string line;
        {
            std::lock_guard<std::mutex> lock(g_out_mutex);
            if (g_out.empty()) return true;
            line = std::move(g_out.front());
            g_out.pop_front();
        }
        if (!write_all(pipe, ov, line)) return false;
    }
}

void handle_line(const std::string& line) {
    Hub& h = hub();
    std::string error;
    auto cmd = protocol::parse_command(line, &error);
    if (!cmd) {
        CB_WARN("Pipe: Nachricht verworfen (%s): %.200s", error.c_str(), line.c_str());
        return;
    }
    CB_DEBUG("cmd %lld %s", static_cast<long long>(cmd->req), cmd->cmd.c_str());
    const std::string& name = cmd->cmd;
    if (name == "get_snapshot") {
        h.ack(cmd->req, protocol::Result::success());
        h.request_snapshot();
    } else if (name.rfind("reshade.", 0) == 0) {
        int64_t req = cmd->req;
        if (h.reshade_queue.push(std::move(*cmd))) h.reshade_work = true;
        else h.ack(req, protocol::Result::failure(protocol::err::Failed));
    } else if (name.rfind("madvr.", 0) == 0) {
        int64_t req = cmd->req;
        if (!h.madvr_queue.push(std::move(*cmd))) h.ack(req, protocol::Result::failure(protocol::err::Failed));
    } else {
        h.ack(cmd->req, protocol::Result::failure(protocol::err::UnknownCmd));
    }
}

// Zeitüberschreitungen und überfällige Snapshots (läuft alle ~100 ms im Pipe-Thread)
void housekeeping() {
    Hub& h = hub();
    const std::chrono::milliseconds timeout(h.settings.command_timeout_ms);
    for (auto& c : h.reshade_queue.expire(timeout)) h.ack(c.req, protocol::Result::failure(protocol::err::Timeout));
    for (auto& c : h.madvr_queue.expire(timeout)) h.ack(c.req, protocol::Result::failure(protocol::err::Timeout));
    if (h.snapshot_overdue(1000ms) && h.take_snapshot_request()) {
        CB_INFO("Kein Frame der madVR-Runtime: Snapshot aus dem Zwischenspeicher");
        h.send_snapshot();
    }
}

void session(HANDLE pipe) {
    Hub& h = hub();
    OVERLAPPED read_ov{};
    OVERLAPPED write_ov{};
    read_ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    write_ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!read_ov.hEvent || !write_ov.hEvent) {
        if (read_ov.hEvent) CloseHandle(read_ov.hEvent);
        if (write_ov.hEvent) CloseHandle(write_ov.hEvent);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_out_mutex);
        g_out.clear();
    }
    bool ok = write_all(pipe, write_ov, protocol::make_hello(g_version, GetCurrentProcessId(), exe_name()));
    if (ok) {
        h.pipe_connected = true;
        CB_INFO("Pipe verbunden");
        h.request_snapshot();
    }

    char chunk[4096];
    std::string pending;
    bool read_active = false;
    while (ok && !g_stop.load()) {
        if (!read_active) {
            ResetEvent(read_ov.hEvent);
            read_ov.Offset = read_ov.OffsetHigh = 0;
            DWORD got = 0;
            if (!ReadFile(pipe, chunk, sizeof(chunk), &got, &read_ov) && GetLastError() != ERROR_IO_PENDING) break;
            read_active = true;
        }
        HANDLE events[2] = {read_ov.hEvent, g_wake};
        DWORD r = WaitForMultipleObjects(2, events, FALSE, 100);
        if (r == WAIT_OBJECT_0) {
            DWORD got = 0;
            read_active = false;
            if (!GetOverlappedResult(pipe, &read_ov, &got, FALSE) || got == 0) break;  // Companion hat geschlossen
            pending.append(chunk, got);
            size_t nl;
            while ((nl = pending.find('\n')) != std::string::npos) {
                std::string line = pending.substr(0, nl);
                pending.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) {
                    try {
                        handle_line(line);
                    } catch (const std::exception& e) {
                        CB_ERROR("Pipe: Fehler bei der Verarbeitung: %s", e.what());
                    } catch (...) {
                        CB_ERROR("Pipe: unbekannter Fehler bei der Verarbeitung");
                    }
                }
            }
            if (pending.size() > kMaxLineBytes) {
                CB_WARN("Pipe: Zeile über %zu Byte, Verbindung wird getrennt", kMaxLineBytes);
                break;
            }
        } else if (r == WAIT_FAILED) {
            break;
        }
        try {
            housekeeping();
        } catch (...) {
            CB_ERROR("Pipe: Fehler in der Zeitüberwachung");
        }
        if (!flush_out(pipe, write_ov)) break;
    }

    h.pipe_connected = false;
    if (read_active) {
        CancelIoEx(pipe, &read_ov);
        DWORD got = 0;
        GetOverlappedResult(pipe, &read_ov, &got, TRUE);
    }
    CloseHandle(read_ov.hEvent);
    CloseHandle(write_ov.hEvent);
    {
        std::lock_guard<std::mutex> lock(g_out_mutex);
        g_out.clear();
    }
    CB_INFO("Pipe getrennt");
}

DWORD WINAPI thread_main(void*) {
    Hub& h = hub();
    bool logged_waiting = false;
    while (!g_stop.load()) {
        try {
            HANDLE pipe = CreateFileW(h.settings.pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_OVERLAPPED, nullptr);
            if (pipe == INVALID_HANDLE_VALUE) {
                DWORD e = GetLastError();
                if (e == ERROR_PIPE_BUSY) {
                    WaitNamedPipeW(h.settings.pipe_name.c_str(), 1000);
                    continue;
                }
                if (!logged_waiting) {
                    CB_INFO("Companion nicht erreichbar (Fehler %lu), neuer Versuch alle %lu ms", e, kReconnectMs);
                    logged_waiting = true;
                }
                // Befehle ohne Verbindung sofort beantworten lassen ist unnötig: es gibt keinen Absender.
                h.reshade_queue.drain();
                h.madvr_queue.drain();
                interruptible_sleep(kReconnectMs);
                continue;
            }
            logged_waiting = false;
            DWORD mode = PIPE_READMODE_BYTE;
            SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);
            session(pipe);
            CloseHandle(pipe);
        } catch (const std::exception& e) {
            CB_ERROR("Pipe-Thread: %s", e.what());
        } catch (...) {
            CB_ERROR("Pipe-Thread: unbekannter Fehler");
        }
        interruptible_sleep(kReconnectMs);
    }
    return 0;
}

}  // namespace

void send_line(const std::string& line) {
    {
        std::lock_guard<std::mutex> lock(g_out_mutex);
        if (g_out.size() >= kMaxOutQueue) {
            if (g_dropped.fetch_add(1) % 100 == 0) CB_WARN("Pipe: Ausgangswarteschlange voll, Nachrichten verworfen");
            return;
        }
        g_out.push_back(line);
    }
    if (g_wake) SetEvent(g_wake);
}

void start(const std::string& addon_version) {
    if (g_started.exchange(true)) return;
    g_version = addon_version;
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);  // Auto-Reset
    hub().set_sender(&send_line);
    HANDLE t = CreateThread(nullptr, 0, thread_main, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    else CB_ERROR("Pipe-Thread konnte nicht gestartet werden (%lu)", GetLastError());
}

void request_stop() { g_stop = true; }

}  // namespace cinebridge::pipe
