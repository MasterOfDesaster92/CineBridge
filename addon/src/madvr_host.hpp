// CineBridge Add-on – madVR-Seite: eigener COM-Thread (MTA), Zugriff über die ROT des MPC-HC-Filtergraphen.
#pragma once

namespace cinebridge::madvr_host {

// Startet den COM-Thread (Befehle + Abfrage alle `madvr_poll_ms`). Mehrfacher Aufruf ist harmlos.
void start();
void request_stop();

}  // namespace cinebridge::madvr_host
