// CineBridge Add-on – Named-Pipe-Client zum Companion (\\.\pipe\cinebridge, JSON-Zeilen).
#pragma once

#include <string>

namespace cinebridge::pipe {

// Startet den Pipe-Thread (verbindet alle 2 s neu). Mehrfacher Aufruf ist harmlos.
void start(const std::string& addon_version);
void request_stop();

// In die Ausgangswarteschlange einreihen (verworfen, wenn nicht verbunden oder Warteschlange voll).
void send_line(const std::string& line);

}  // namespace cinebridge::pipe
