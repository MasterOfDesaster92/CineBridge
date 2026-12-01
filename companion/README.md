# CineBridge Companion

Tray-App (.NET 8) auf dem HTPC: Brücke zwischen dem Add-on im MPC-HC-Prozess (Named Pipe) und Home Assistant
(WebSocket). Architektur: [`docs/ARCHITECTURE.md`](../docs/ARCHITECTURE.md) §2, Protokoll: [`docs/PROTOCOL.md`](../docs/PROTOCOL.md).

## Aufbau

| Ordner | Inhalt |
|---|---|
| `src/CineBridge.Core` | Plattformunabhängige Logik: Zustand und Patches, Pipe-Server, WebSocket-Server (Kestrel), Befehls-Routing, MPC-HC-Poller, mDNS, Konfiguration |
| `src/CineBridge.Companion` | Windows-Tray-App (reines Win32, kein WinForms), Anzeige-API (`QueryDisplayConfig`), Notfall-Tastendienst (`SendInput`) |
| `tools/AddonSimulator` | Bildet die Pipe-Seite des Add-ons nach (Beispieldaten: 55 Uniforms aus `spikes/logs/uniforms_runtime.txt`) |
| `tests/CineBridge.Core.Tests` | xUnit: Zustand/Patches, Protokoll, Ende-zu-Ende über echte Pipe und echten WebSocket |
| `install/` | `Install-CineBridge.ps1` / `Uninstall-CineBridge.ps1` (Autostart per Aufgabenplanung) |

## Bauen und Testen

```
dotnet test companion/CineBridge.Companion.sln
dotnet publish companion/src/CineBridge.Companion -c Release -o publish   # Einzeldatei, win-x64, ~47 MB
```

## Installation auf dem HTPC

1. `CineBridge.Companion.exe` und `install\Install-CineBridge.ps1` aus dem CI-Artefakt in einen Ordner legen.
2. PowerShell **als Administrator** (nur für die Firewall-Regel): `.\Install-CineBridge.ps1 -OpenFirewall`.
   Ohne Administratorrechte läuft es ohne `-OpenFirewall`.
3. Tray-Symbol (blauer Kreis) → „Token kopieren“ und in Home Assistant eintragen (oder per Zeroconf finden lassen).
4. In MPC-HC das Web-Interface aktivieren (Optionen → Player → Web-Interface, Port 13579), damit Datei,
   Status und Position gemeldet werden.

Der Task startet den Companion bei der Anmeldung und prüft danach jede Minute: Läuft er nicht (Absturz oder
beendet), wird er neu gestartet. Eine zweite Instanz beendet sich sofort.

Das gilt auch nach „Beenden“ im Tray. Soll er aus bleiben, die Aufgabe „CineBridge Companion“ in der
Aufgabenplanung deaktivieren.

## Konfiguration

`%APPDATA%\CineBridge\config.json` (wird beim ersten Start mit zufälligem Token und stabiler `companion_id` angelegt):

| Feld | Standard | Bedeutung |
|---|---|---|
| `port` / `bind` | `8765` / `0.0.0.0` | WebSocket `ws://<htpc>:<port>/ws` |
| `token` | zufällig | Gemeinsames Geheimnis für HA |
| `companion_id` | zufällige GUID | Stabile Kennung (auch im mDNS-TXT `id=`) |
| `pipe_name` | `cinebridge` | Named Pipe für das Add-on |
| `madvr_profile_group` | leer | Nur diese madVR-Profilgruppe an HA melden (Pfad oder letzter Pfadteil); leer = alle |
| `category_filter` | `[]` | Nur ReShade-Parameter dieser Kategorien melden; leer = alle (HA wählt selbst die Standard-Entitäten) |
| `effect_filter` | `[]` | Nur Parameter und Techniken dieser Effektdateien melden (z. B. `["nnDYKOREL_reworked_no_logo.fx"]`); leer = alle |
| `mpc_hc_web_port` / `mpc_hc_process` | `13579` / `mpc-hc64` | MPC-HC-Web-Interface und Prozessname |
| `mdns_enabled` | `true` | Ankündigung `_cinebridge._tcp.local.` |
| `advertise_addresses` | `[]` | IPv4-Adressen für die mDNS-Ankündigung. Leer = nur Schnittstelle(n) mit Standard-Gateway (verhindert, dass HA die Adresse eines Nebennetzes ohne Route übernimmt) |

Log: `%APPDATA%\CineBridge\companion.log` (rotiert bei 2 MB).

## Verhalten, das nicht aus dem Protokoll hervorgeht

- **Nachrichtennummer auf dem WebSocket:** `req` (Befehl und `result`), `id` bleibt die Uniform-/Technik-ID.
- Genau ein Add-on-Client; ein neuer (`hello`) ersetzt den alten. Fehlt nach `hello` 2 s lang ein `snapshot`,
  fordert der Companion ihn mit `get_snapshot` an.
- Nach erfolgreichem `ack` zieht der Companion den Zustand sofort nach (Uniform, Technik, Effekte, Zoom), ohne auf das
  Event zu warten; ein doppeltes Event erzeugt keinen zweiten Patch.
- Patches werden nur bei echter Änderung erzeugt und gehen an alle Clients in der Reihenfolge der Änderungen;
  `state` ist für jeden Client die erste Nachricht, danach lückenlos `patch`.
- Verliert das Add-on die Verbindung: `addon_connected=false`, `reshade`/`madvr` → `{available:false}`,
  Befehle antworten `addon_not_connected`.
- `madvr.osd_message` ohne `ms` bekommt 3000. Befehle ohne gültige `req` → `bad_request` mit `req: null`.
- Player-Position wird alle 5 s gemeldet (Zustand/Datei/Dauer sofort), damit HA nicht jede Sekunde einen Patch bekommt.
- WebSocket-Clients ohne Nachricht seit 90 s werden getrennt (HA pingt alle 30 s). Falsches Token: Antwort nach 1 s.

## Simulator

```
dotnet run --project companion/tools/AddonSimulator -- --pipe cinebridge
```

Eingaben: `uniform <name> <wert>` (Änderung „in der ReShade-Oberfläche“), `fps <wert>`, `drop` (Verbindungsabbruch), `quit`.

## Nicht auf echter Hardware geprüft

Linux-CI-Umgebung: Pipe, WebSocket, Zustand und Befehle sind getestet. Ungetestet bis zum Lauf am HTPC:
Tray-Symbol/Menü, Anzeige-API (Auflösung, Refresh-Rate, HDR), Tastendienst, mDNS-Erkennung in HA, Aufgabenplanung.
