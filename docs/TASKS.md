# CineBridge – Teilaufgaben

Grundlage: `docs/ARCHITECTURE.md`, `docs/PROTOCOL.md`, Spike-Code in `spikes/`, Bericht `docs/spikes/BERICHT.md`.
Jede Aufgabe arbeitet in ihrem Ordner, auf einem eigenen Branch, und liefert einen PR gegen `main`.
Protokolländerungen nur per PR auf `docs/PROTOCOL.md` und mit Abstimmung der anderen Aufgaben.

| # | Aufgabe | Ordner | Sprache | Modell | Abhängig von |
|---|---|---|---|---|---|
| 1 | ReShade-/madVR-Add-on | `addon/` | C++20, CMake, MSVC | Sonnet (Opus bei COM-/Threading-Problemen) | – |
| 2 | Companion | `companion/` | C# .NET 8 | Sonnet | – |
| 3 | HA-Integration | `custom_components/cinebridge/` | Python | Sonnet | – |
| 4 | Ende-zu-Ende-Test, Installation, Dashboard, Migration der HA-Skripte | `docs/`, `tools/` | – | Sonnet | 1–3 |

## 1. Add-on (`addon/`)

- CMake-Projekt, ReShade-Header v6.3.3 als Git-Submodul oder FetchContent (Tag `v6.3.3`, nur `include/`),
  madVR-Header: Schnittstellen aus `mvrInterfaces.h` nachdeklarieren (nicht die madVR-Datei einchecken).
- Ausgabe `cinebridge.addon64`; GitHub-Actions-Build auf `windows-latest`.
- Umsetzung laut ARCHITECTURE.md §1 und PROTOCOL.md §2; Spike-Code `spikes/addon/cinebridge_spike.cpp` als Vorlage
  (ROT-Suche, Profil-/Zoom-Aufrufe, Uniform-Annotationen).
- Tests: Unit-Tests für JSON-Kodierung/Queue; Laufzeittests auf dem HTPC (siehe CLAUDE.md, Abschnitt HTPC).
- Abnahme: alle `cmd` aus PROTOCOL.md §2 funktionieren auf dem HTPC; Events kommen bei Änderungen in der
  ReShade-Oberfläche; Dateiwechsel und Player-Neustart ohne Absturz.

## 2. Companion (`companion/`)

- .NET-8-Lösung, Tray-App (WinForms oder WPF), Single-File-Publish, GitHub-Actions-Build.
- Pipe-Server, WebSocket-Server (Kestrel oder `HttpListener`), Token, mDNS `_cinebridge._tcp`, Status-Cache,
  Patch-Erzeugung, MPC-HC-Web-Interface-Poller, Anzeige-API, Konfigurationsdatei, Autostart/Watchdog
  (Aufgabenplanung, Installationsskript).
- Ein **Add-on-Simulator** (`companion/tools/AddonSimulator`), der die Pipe-Seite des Add-ons nachbildet –
  damit Companion und HA-Integration ohne Player testbar sind. Beispieldaten aus `spikes/logs/uniforms_runtime.txt`.
- Tests: xUnit für Zustand/Patches/Protokoll.

## 3. HA-Integration (`custom_components/cinebridge/`)

- HACS-Struktur (`hacs.json`, `manifest.json` mit `zeroconf: ["_cinebridge._tcp.local."]`, `iot_class: local_push`).
- Config-Flow (Zeroconf + manuell), Options-Flow (Kategorien für standardmäßig aktivierte Parameter, madVR-Profilgruppe).
- Push-Coordinator über WebSocket (aiohttp), Backoff, `unavailable` bei Verbindungsverlust.
- Entitäten und Dienste laut ARCHITECTURE.md; Übersetzungen `de` und `en`.
- Tests mit `pytest-homeassistant-custom-component` gegen einen Fake-Server (Protokoll aus PROTOCOL.md §3).

## 4. Ende-zu-Ende und Migration

- Installationsanleitung (ReShade-Add-on-Build, Add-on kopieren, Companion installieren, HA-Integration via HACS).
- Soak-Test auf dem HTPC: mehrere Filme, Dateiwechsel, HDR, Player-/Companion-/HA-Neustart.
- Kino-Dashboard-Karte; bestehende Skripte (`script.madvr_bildformat_*`, `script.kodi_reshade_*`,
  `script.kodi_madvr_status`) auf die neuen Entitäten umstellen – erst nach Freigabe durch Fabian.
