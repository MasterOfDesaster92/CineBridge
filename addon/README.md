# CineBridge Add-on (`cinebridge.addon64`)

ReShade-Add-on für MPC-HC. Steuert ReShade-Presets/-Shader und madVR im Player-Prozess und spricht über die Named Pipe
`\\.\pipe\cinebridge` (JSON-Zeilen) mit dem Companion. Verbindlich: `docs/ARCHITECTURE.md` §1 und `docs/PROTOCOL.md` §2.

## Bauen

Voraussetzung: Visual Studio 2022 oder neuer (MSVC, x64), CMake ≥ 3.24, Internetzugang für den ReShade-Header
(Tag `v6.3.3`, nur `include/`; per `FetchContent`).

```
cmake -S addon -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

Ergebnis: `build\Release\cinebridge.addon64`. Offline: `-DRESHADE_INCLUDE_DIR=<Ordner mit reshade.hpp>`.
Der portable Kern (JSON, Protokoll, Modell, Queue, Zoom-Planung) baut und testet auch unter Linux; GitHub Actions
(`.github/workflows/addon.yml`) macht beides.

Die madVR-Schnittstellen sind in `src/madvr_interfaces.h` nachdeklariert (nach `mvrInterfaces.h` v1.0.10); die
Original-Datei und madVR/ReShade-Quelltexte werden nicht eingecheckt.

## Installation

1. ReShade 6.3.3 **„with full add-on support“** als `d3d9.dll` in den MPC-HC-Ordner (der Standard-Build lädt keine Add-ons).
2. `cinebridge.addon64` in den MPC-HC-Ordner kopieren (neben `d3d9.dll`).
3. Optional `cinebridge.ini` daneben (alle Werte sind optional):

```
[cinebridge]
pipe=\\.\pipe\cinebridge
autosave=1              ; Änderungen aus HA nach Ruhezeit im Preset speichern (Entscheidung Fabian)
autosave_delay_ms=1000
madvr_poll_ms=2000
command_timeout_ms=2000
log_level=1             ; 0 Debug, 1 Info, 2 Warn, 3 Error
```

Log: `cinebridge.log` neben dem Add-on (rotierend, 1 MB; Ausweichort `%LOCALAPPDATA%\CineBridge`).

## Aufbau

| Datei | Aufgabe |
|---|---|
| `src/main.cpp` | `DllMain`, Registrierung, DLL wird festgehalten (kein Entladen) |
| `src/reshade_host.cpp` | Befehle im `reshade_present` der madVR-Runtime (Fensterklasse `madVR`), Rückmeldung über `reshade_set_*`-Ereignisse |
| `src/madvr_host.cpp` | MTA-Thread: madVR über ROT (`!FilterGraph … pid <eigene>`), Info-Poll, Profile, Zoom, OSD |
| `src/pipe_client.cpp` | Pipe-Client (überlappende E/A, Wiederverbindung alle 2 s, Ausgangswarteschlange) |
| `src/hub.*` | gemeinsamer Zustand, Warteschlangen, Zwischenspeicher für Snapshots |
| `src/json.hpp`, `protocol.*`, `model.*`, `madvr_plan.*`, `command_queue.hpp` | plattformunabhängiger, getesteter Kern |

## Verhalten im Detail

- **Frist:** Ein `reshade.*`-Befehl wird nur im `reshade_present` der madVR-Runtime ausgeführt; kommt innerhalb von
  2 s kein Frame, antwortet das Add-on mit `timeout`. `madvr.*`-Befehle laufen auf dem COM-Thread.
- **ReShade-Ereignisse:** Änderungen in der ReShade-Oberfläche werden gesammelt und im nächsten Frame mit dem
  *tatsächlichen* Wert gesendet (nicht dem Wert „vor der Änderung“ aus dem Ereignis). Mehr als 32 Änderungen auf einmal
  (Presetwechsel) werden zu einem `snapshot`.
- **Presetwechsel:** nur auf Presets aus der Preset-Liste (`*.ini` im Ordner des aktuellen Presets, ohne `ReShade*.ini`).
  ReShade speichert dabei das alte Preset (gewollt).
- **Speichern:** Mit `autosave=1` ruft das Add-on nach einer Änderung per Befehl `save_current_preset()` auf.
- **madVR:** Es wird keine Referenz auf den Filter gehalten; jede Abfrage sucht ihn neu in der ROT und gibt ihn danach
  frei. Profilgruppen werden bei geänderter Einstellungsrevision neu eingelesen.
- **Fehlerfestigkeit:** jede Ausnahme wird gefangen und geloggt; ohne Companion läuft das Add-on folgenlos weiter.

## Stand / offen

- Laufzeittest am HTPC (RDP-Sitzung, 1920×1200) am 01.12.: Verbindung, alle ReShade-Befehle, Zoom, OSD, Dateiwechsel,
  Vollbild, Pipe- und Player-Neustart ohne Fehler; die Befunde (Profile, Zoom-Zustand, Wertebereich, Preset-Ereignis,
  Preset-Liste, leere Zwischen-Snapshots) sind behoben und stehen zur Wiederholung an.
- Nicht getestet: Ereignisse aus der ReShade-Oberfläche, Betrieb am Beamer (HDR, Exclusive Mode).
- `madVR`: `setZoomMode` setzt die Zoom-Faktoren zurück; das Add-on meldet danach 1,0.
- Nicht umgesetzt: `reshade.errors` (ReShade bietet in API 14 keinen Zugriff auf die Kompilierfehler).
- Ohne geöffnete Datei meldet ein Snapshot `reshade.available=false`. Es gibt dafür kein eigenes Ereignis (kein
  Protokolleintrag); der Companion kann den Zustand aus dem Player-Status ableiten.
