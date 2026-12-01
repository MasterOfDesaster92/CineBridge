// CineBridge Add-on – Logdatei `cinebridge.log` (rotierend). Thread-sicher, wirft nie.
#pragma once

#include <string>

namespace cinebridge::log {

enum class Level { Debug = 0, Info = 1, Warn = 2, Error = 3 };

// Verzeichnis ermitteln (neben dem Add-on, sonst %LOCALAPPDATA%\CineBridge) und Mindestlevel setzen.
void init(void* module, Level min_level);
void write(Level level, const char* fmt, ...);
std::wstring module_directory(void* module);  // Ordner der Add-on-DLL, mit abschließendem '\'

}  // namespace cinebridge::log

#define CB_DEBUG(...) ::cinebridge::log::write(::cinebridge::log::Level::Debug, __VA_ARGS__)
#define CB_INFO(...) ::cinebridge::log::write(::cinebridge::log::Level::Info, __VA_ARGS__)
#define CB_WARN(...) ::cinebridge::log::write(::cinebridge::log::Level::Warn, __VA_ARGS__)
#define CB_ERROR(...) ::cinebridge::log::write(::cinebridge::log::Level::Error, __VA_ARGS__)
