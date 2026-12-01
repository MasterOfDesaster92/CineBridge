// CineBridge Add-on (cinebridge.addon64) – Einstieg. Siehe docs/ARCHITECTURE.md §1.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <reshade.hpp>

#include "hub.hpp"
#include "log.hpp"
#include "madvr_host.hpp"
#include "pipe_client.hpp"
#include "reshade_host.hpp"

#ifndef CINEBRIDGE_VERSION
#define CINEBRIDGE_VERSION "0.0.0"
#endif

extern "C" __declspec(dllexport) const char* NAME = "CineBridge";
extern "C" __declspec(dllexport) const char* DESCRIPTION = "Steuerung von ReShade und madVR aus Home Assistant (CineBridge)";

namespace {
bool g_registered = false;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        try {
            if (!reshade::register_addon(module)) return FALSE;
            g_registered = true;

            // Die DLL darf nie entladen werden, solange eigene Threads laufen.
            HMODULE pinned = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               reinterpret_cast<LPCWSTR>(&DllMain), &pinned);

            cinebridge::Hub& hub = cinebridge::hub();
            const std::wstring ini = cinebridge::log::module_directory(module) + L"cinebridge.ini";
            cinebridge::load_settings(hub.settings, ini);
            cinebridge::log::init(module, static_cast<cinebridge::log::Level>(hub.settings.log_level));
            CB_INFO("=== CineBridge Add-on %s geladen (ReShade-API %d, pid %lu)", CINEBRIDGE_VERSION, static_cast<int>(RESHADE_API_VERSION),
                    GetCurrentProcessId());

            cinebridge::reshade_host::register_events();
            cinebridge::pipe::start(CINEBRIDGE_VERSION);
            cinebridge::madvr_host::start();
        } catch (...) {
            // Ein Fehler beim Start darf den Player nie beenden; das Add-on bleibt dann einfach inaktiv.
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        cinebridge::pipe::request_stop();
        cinebridge::madvr_host::request_stop();
        if (g_registered) reshade::unregister_addon(module);
    }
    return TRUE;
}
