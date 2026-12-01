# CineBridge – Home-Assistant-Integration

Steuert madVR und ReShade auf dem HTPC über den CineBridge-Companion (siehe `docs/ARCHITECTURE.md`, `docs/PROTOCOL.md`).

## Installation (HACS)

1. HACS → Benutzerdefinierte Repositories → `MasterOfDesaster92/CineBridge` (Kategorie *Integration*).
2. CineBridge installieren, HA neu starten.
3. Einstellungen → Geräte & Dienste: der Companion wird per Zeroconf (`_cinebridge._tcp`) gefunden;
   Token aus `%APPDATA%\CineBridge\config.json` eingeben. Alternativ manuell (Host, Port 8765, Token).

## Optionen

- **Shader-Kategorien:** Parameter dieser Kategorien werden als Entitäten aktiviert (Standard: „EINFACHE KONFIGURATION“).
  Neu hinzugefügte Kategorien aktivieren bisher vom System deaktivierte Entitäten; alle anderen bleiben in der
  Entitätenliste vorhanden, aber deaktiviert.
- **madVR-Profilgruppe:** Pfad der Gruppe für das Bildformat-Select (leer = erste Gruppe).

## Verhalten

- Push über WebSocket; bei Verbindungsverlust Wiederverbindung mit Backoff (1 s … 60 s), Entitäten sind `unavailable`.
- Änderungen aus HA werden vom Add-on zurückgelesen und dauerhaft im ReShade-Preset gespeichert.
- Dienste: `cinebridge.set_shader_value`, `set_technique`, `save_preset`, `madvr_set_zoom`, `madvr_osd_message`,
  `send_key` (Notfall, nur mit Fokus auf MPC-HC).

## Tests

```
pip install pytest-homeassistant-custom-component
cd tests/ha_integration && pytest
```
Die Tests laufen gegen einen Fake-Companion (`tests/ha_integration/fake_server.py`).
