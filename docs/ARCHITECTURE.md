# CineBridge – Architektur

Stand: 01.12.2026, nach den Spikes (siehe `docs/spikes/BERICHT.md`).

CineBridge macht madVR (0.92.17, PC-Version) und ReShade (6.3.3) im MPC-HC-Prozess auf dem HTPC
aus Home Assistant steuerbar – mit echter Rückmeldung, ohne Tastendrücke und ohne Fensterfokus.

## Bausteine

```
Home Assistant                         HTPC (Windows, Benutzersitzung)
┌───────────────────────────┐          ┌────────────────────────────────────────────────────────┐
│ custom_components/        │  WS/JSON │ companion/  CineBridge Companion (.NET 8, Tray-App)    │
│   cinebridge              │◄────────►│   WebSocket-Server, Status-Cache, mDNS, Token          │
│ (Config-Flow, Zeroconf,   │  Push    │   MPC-HC-Web-Interface, Anzeige-API, madVR-Netzprotokoll│
│  Entitäten, Dienste)      │          │        ▲ Named Pipe \\.\pipe\cinebridge (JSON-Zeilen)   │
└───────────────────────────┘          │        ▼                                               │
                                       │ ┌──────── mpc-hc64.exe ───────────────────────────────┐│
                                       │ │ ReShade 6.3.3 (Add-on-Build) als d3d9.dll           ││
                                       │ │   └ addon/  cinebridge.addon64                      ││
                                       │ │        ├ ReShade-API (Presets, Uniforms, Techniken) ││
                                       │ │        └ madVR via ROT → IMadVRInfo/Settings2/Command││
                                       │ └─────────────────────────────────────────────────────┘│
                                       └────────────────────────────────────────────────────────┘
```

### 1. Add-on `cinebridge.addon64` (C++, `addon/`)

Einziger Agent im Player. Bewusst schlank: keine Netzwerk-Server, keine blockierenden Aufrufe im Render-Pfad.

- **Runtime-Auswahl:** MPC-HC erzeugt mehrere Effect-Runtimes (je `ReShadeN.ini`). Relevant ist nur die Runtime,
  deren Fenster die Klasse `madVR` hat (`reshade_present` → `runtime->get_hwnd()` → `GetClassNameW`). Nicht auf
  die INI-Nummer verlassen.
- **ReShade-Zugriff** nur im Render-Thread: Befehle aus der Pipe kommen in eine thread-sichere Queue und werden in
  `reshade_present` der madVR-Runtime abgearbeitet. Ergebnis (zurückgelesener Wert) als `ack` + Event.
- **Rückmeldung** von Änderungen in der ReShade-Oberfläche über die Events `reshade_set_uniform_value`,
  `reshade_set_technique_state`, `reshade_set_current_preset_path`, `reshade_reloaded_effects`
  (Reload ⇒ neuer Snapshot).
- **madVR-Zugriff** auf einem eigenen MTA-Thread (`CoInitializeEx(COINIT_MULTITHREADED)`): Filtergraph über die
  ROT (`!FilterGraph … (MPC-HC)`) suchen, Filter mit `CLSID_madVR` finden, `IMadVRInfo`, `IMadVRSettings2`,
  `IMadVRCommand` abfragen. Referenz **nicht** über das Ende der Wiedergabe halten; bei Graph-Wechsel
  (Dateiwechsel) neu suchen. Poll alle 2 s für Info-Werte, Änderungen als Event.
- **Pipe-Client:** verbindet sich mit `\\.\pipe\cinebridge`, Wiederverbindung alle 2 s, eigener Thread.
  Läuft der Companion nicht, arbeitet das Add-on folgenlos weiter.
- **Fehlerfestigkeit:** jede Exception gefangen und geloggt (`cinebridge.log` neben `ReShade.log`, rotierend);
  nie eine Ausnahme in ReShade/madVR durchreichen. DLL nach Laden nicht entladen, solange Threads laufen.

### 2. Companion (.NET 8, `companion/`)

Tray-App mit Autostart in der Benutzersitzung (kein Windows-Dienst: Session 0 hat keinen Desktop).

- **Pipe-Server** für das Add-on (genau ein aktiver Client; neuer Client ersetzt alten).
- **WebSocket-Server** für HA (`ws://<htpc>:8765/ws`, Port konfigurierbar), Token-Authentifizierung,
  mehrere Clients erlaubt. Ankündigung per mDNS/Zeroconf `_cinebridge._tcp.local.`.
- **Zustand** = Snapshot vom Add-on + eigene Quellen. Sendet an HA zuerst `state` (komplett), dann `patch`.
- **Eigene Quellen:** MPC-HC-Web-Interface (`/variables.html`: Datei, Status, Position, Dauer),
  Windows-Anzeige (aktueller Modus, Refresh-Rate, HDR an/aus über `DisplayConfigGetDeviceInfo`),
  Prozessüberwachung `mpc-hc64.exe`.
- **Reserve-Rückmeldung (optional, Phase 2):** madVR-Netzprotokoll (`GetSettings` liefert live
  `activeProfile`); Port wird über den Prozess ermittelt (beobachtet: 60562).
- **Konfiguration:** `%APPDATA%\CineBridge\config.json` (Port, Token, madVR-Profilgruppe, Kategorie-Filter).
- **Watchdog:** Aufgabenplanung startet den Companion bei Anmeldung und nach Absturz neu.

### 3. HA-Integration `cinebridge` (Python, `custom_components/cinebridge/`)

HACS-fähig, Config-Flow mit Zeroconf-Erkennung und manueller Eingabe (Host, Port, Token).
Ein Push-Coordinator je Companion; Wiederverbindung mit Backoff; ohne Verbindung sind alle Entitäten
`unavailable`.

## Datenfluss (Beispiel: Shader-Wert setzen)

1. HA `select.select_option` auf „Rauschfilter“ → WS `{"type":"cmd","id":17,"cmd":"reshade.set_uniform",...}`
2. Companion validiert, leitet per Pipe weiter (eigene `req`-Nummer, Zuordnung zur WS-`id`).
3. Add-on setzt im nächsten `reshade_present`, liest zurück, sendet `ack` (mit tatsächlichem Wert) und Event.
4. Companion antwortet HA mit `result` und verteilt `patch` an alle Clients.

## Entscheidungen

| Thema | Entscheidung | Grund |
|---|---|---|
| madVR-Steuerung | Im Add-on über ROT + madVR-COM-Schnittstellen | Spike B: funktioniert, ohne Fokus |
| Tastendrücke | Nur Notfall-Dienst, nicht Teil der normalen Steuerung | Spike D: ohne Fokus wirkungslos |
| ReShade-Build | „with full add-on support“ dauerhaft | Standard-Build überspringt Add-ons |
| Speichern | Änderungen aus HA werden dauerhaft im Preset gespeichert (ReShade-Verhalten beibehalten, `AutoSavePreset=1`) | Entscheidung Fabian 01.12. |
| Netzwerk im Player | Nein, nur Named Pipe | Stabilität des Players |
| Transport HA | Eigener WebSocket statt MQTT | Dynamische Uniform-Listen, Dienste mit Antwort |

## HA-Entitäten

| Gerät | Entität | Typ | Standard |
|---|---|---|---|
| madVR | Bildformat (Profile der konfigurierten Gruppe, z. B. „Zoom“, „Format Wechsel“, + „Automatisch“) | `select` | an |
| madVR | Quellauflösung, AR-korrigierte Größe, erkannter Bildbereich (Crop), Bildrate, Refresh-Rate, Anzeigemodus, YUV-Matrix | `sensor` | an |
| madVR | HDR-Ausgabe, Exklusivmodus | `binary_sensor` | an |
| madVR | Zoom-Faktor X/Y | `number` | aus |
| ReShade | Preset | `select` | an |
| ReShade | Effekte gesamt | `switch` | an |
| ReShade | Preset speichern | `button` | an |
| ReShade | Parameter `combo` → `select`, `checkbox`/bool → `switch`, `slider`/`drag` → `number` | dynamisch | an nur für konfigurierte Kategorien (Standard: „EINFACHE KONFIGURATION“) |
| ReShade | Techniken | `switch` | aus |
| CineBridge | Verbunden, Add-on verbunden, Version, Player-Status, Datei | `binary_sensor`/`sensor` | an |

Unique-IDs der Shader-Parameter: `<companion-id>_reshade_<effect>_<uniform>` (Uniform-Namen sind stabil, Labels
können sich ändern). Unbekannte `ui_type` (z. B. `a8AF`) nach Datentyp abbilden.

Dienste: `cinebridge.set_shader_value`, `cinebridge.set_technique`, `cinebridge.save_preset`,
`cinebridge.madvr_set_zoom`, `cinebridge.madvr_osd_message` (IMadVRTextOsd, für Rückmeldung im Bild).

## Risiken

| Risiko | Gegenmaßnahme |
|---|---|
| Add-on-Fehler beendet MPC-HC | Minimaler Code im Render-Pfad, Queue, alle Fehler gefangen; Soak-Test über mehrere Filme |
| Unerklärtes Beenden von MPC-HC im Spike (07:32) | Im Stabilitätstest beobachten, `cinebridge.log` + ReShade.log auswerten |
| ROT-Eintrag fehlt in anderer MPC-HC-Version | Version beim Start loggen; Fallback-Hook auf `CoCreateInstance(CLSID_madVR)` |
| ReShade-Update ändert API | API-Version prüfen (Spike: 14), in HA melden |
| `refreshRate` aus madVR unplausibel (8,42 Hz im Spike) | Refresh-Rate zusätzlich aus Windows-Anzeige-API, im Projektorbetrieb prüfen |
| Shader-Kompilierfehler X3511 in Neben-Runtime | Nur madVR-Runtime nutzen; Fehler in HA als Attribut melden |
