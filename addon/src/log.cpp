#include "log.hpp"

#include <windows.h>
#include <shlobj.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <mutex>

namespace cinebridge::log {

namespace {
std::mutex g_mutex;
std::wstring g_path;
std::atomic<int> g_level{static_cast<int>(Level::Info)};
constexpr long long kMaxBytes = 1024 * 1024;

const char* name(Level l) {
    switch (l) {
        case Level::Debug: return "DEBUG";
        case Level::Info: return "INFO ";
        case Level::Warn: return "WARN ";
        case Level::Error: return "ERROR";
    }
    return "?";
}

bool can_write(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

void rotate_if_needed() {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &a)) return;
    long long size = (static_cast<long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    if (size < kMaxBytes) return;
    std::wstring old = g_path + L".1";
    MoveFileExW(g_path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
}
}  // namespace

std::wstring module_directory(void* module) {
    wchar_t buf[MAX_PATH * 2] = L"";
    DWORD n = GetModuleFileNameW(static_cast<HMODULE>(module), buf, static_cast<DWORD>(std::size(buf)));
    std::wstring p(buf, n);
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"" : p.substr(0, pos + 1);
}

void init(void* module, Level min_level) {
    try {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_level = static_cast<int>(min_level);
        std::wstring primary = module_directory(module) + L"cinebridge.log";
        if (can_write(primary)) {
            g_path = primary;
            return;
        }
        wchar_t appdata[MAX_PATH] = L"";
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appdata))) {
            std::wstring dir = std::wstring(appdata) + L"\\CineBridge";
            CreateDirectoryW(dir.c_str(), nullptr);
            std::wstring fallback = dir + L"\\cinebridge.log";
            if (can_write(fallback)) g_path = fallback;
        }
    } catch (...) {
    }
}

void write(Level level, const char* fmt, ...) {
    try {
        if (static_cast<int>(level) < g_level.load()) return;
        char msg[2048];
        va_list args;
        va_start(args, fmt);
        vsnprintf(msg, sizeof(msg), fmt, args);
        va_end(args);

        SYSTEMTIME t;
        GetLocalTime(&t);
        char line[2200];
        int n = snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u.%03u [%s] [tid %5lu] %s\r\n", t.wYear, t.wMonth, t.wDay,
                         t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, name(level), GetCurrentThreadId(), msg);
        if (n <= 0) return;
        if (n > static_cast<int>(sizeof(line))) n = static_cast<int>(sizeof(line));

        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_path.empty()) return;
        rotate_if_needed();
        HANDLE h = CreateFileW(g_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(h, line, static_cast<DWORD>(n), &written, nullptr);
        CloseHandle(h);
    } catch (...) {
    }
}

}  // namespace cinebridge::log
