// CineBridge Add-on – ReShade-Seite: Befehle im Render-Thread, Rückmeldung über ReShade-Ereignisse.
#pragma once

namespace cinebridge::reshade_host {

// Meldet die Ereignis-Callbacks bei ReShade an (aus DllMain, nach register_addon).
void register_events();

}  // namespace cinebridge::reshade_host
