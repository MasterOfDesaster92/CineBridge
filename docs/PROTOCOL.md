# CineBridge – Protokolle (v1)

Zwei Strecken, gleiche Nachrichtenform (JSON-Objekte, UTF-8):

- **Pipe** Add-on ⇄ Companion: `\\.\pipe\cinebridge`, Add-on ist Client. Eine Nachricht pro Zeile (`\n`).
- **WebSocket** Companion ⇄ HA: `ws://<host>:<port>/ws` (Standard-Port 8765). Eine Nachricht pro Text-Frame.

Feldnamen in `snake_case`. Unbekannte Felder werden ignoriert (Vorwärtskompatibilität).
Protokolländerungen nur per PR auf diese Datei; Version in `protocol` erhöhen, wenn inkompatibel.

## 1. Gemeinsame Typen

### Uniform (ReShade-Parameter)

```json
{
  "id": "nnDYKOREL_reworked_no_logo.fx::a6DF",
  "effect": "nnDYKOREL_reworked_no_logo.fx",
  "name": "a6DF",
  "type": "int",              // "int" | "uint" | "float" | "bool"
  "components": 1,             // nur 1 wird in HA als Entität abgebildet; >1 nur per Dienst
  "value": 2,                  // Zahl/bool, bei components>1 ein Array
  "ui_type": "combo",          // wie im Shader; unbekannte Werte (z. B. "a8AF") weitergeben
  "label": "Rauschfilter",     // ui_label, getrimmt (Shader enthält "\n" und Leerzeichen)
  "category": "EINFACHE KONFIGURATION",
  "items": ["AUS", "gering", "mittel", "stark", "sehr stark"],   // ui_items, sonst []
  "min": null, "max": null, "step": null,                         // ui_min/ui_max/ui_step, sonst null
  "tooltip": "Wie stark der Rauschfilter eingesetzt wird (0=aus,4=maximal)"
}
```

### Technik

```json
{ "id": "nnDYKOREL_reworked_no_logo.fx::nnDYKOREL_20251112", "effect": "nnDYKOREL_reworked_no_logo.fx",
  "name": "nnDYKOREL_20251112", "enabled": true }
```

### ReShade-Zustand

```json
{
  "available": true,
  "version": "6.3.3.1921", "api_version": 14,
  "preset": "C:\\Program Files\\MPC-HC\\JVC NZ9.ini",
  "presets": ["C:\\Program Files\\MPC-HC\\JVC NZ9.ini", "..."],   // *.ini im Preset-Ordner ohne ReShade*.ini
  "effects_enabled": true,
  "techniques": [ /* Technik */ ],
  "uniforms": [ /* Uniform */ ],
  "errors": ["X3511 ..."]     // optional, Kompilierfehler der madVR-Runtime
}
```

Preset-Liste: alle `*.ini` im Ordner des aktuellen Presets, ausgenommen `ReShade.ini`, `ReShade<n>.ini`.
Anzeigename in HA = Dateiname ohne `.ini`.

### madVR-Zustand

```json
{
  "available": true,
  "version": "0.92.17.0",
  "profile_groups": [
    { "path": "processing\\Profile Group 1", "profiles": ["Format Wechsel", "Zoom"],
      "active": "Zoom", "autoselect": false }
  ],
  "info": {
    "original_video_size": [1920, 1080],
    "ar_adjusted_video_size": [1920, 1080],
    "video_crop_rect": [0, 140, 1919, 939],
    "video_output_rect": [0, 0, 2855, 1606],
    "cropped_video_output_rect": [0, 3, 3840, 1603],
    "frame_rate": 23.976,                 // aus REFERENCE_TIME umgerechnet
    "refresh_rate": 60.0,
    "display_mode_size": [3840, 1606],
    "yuv_matrix": "TV.709",
    "hdr_output": false,
    "exclusive_mode_active": false,
    "rotation": 0
  },
  "zoom": { "mode": null, "factor_x": 1.0, "factor_y": 1.0 }   // zuletzt per CineBridge gesetzt, sonst Standard
}
```

## 2. Pipe (Add-on ⇄ Companion)

### Add-on → Companion

| `type` | Inhalt | Wann |
|---|---|---|
| `hello` | `protocol: 1`, `addon_version`, `pid`, `exe` | nach Verbindungsaufbau |
| `snapshot` | `reshade` (ReShade-Zustand), `madvr` (madVR-Zustand) | nach `hello`, nach `reshade_reloaded_effects`, auf `get_snapshot` |
| `event` | `topic` + Daten, siehe unten | bei jeder Änderung |
| `ack` | `req`, `ok`, `value?`, `error?` | Antwort auf jedes `cmd` |
| `log` | `level`, `message` | optional, Warnungen/Fehler |

Event-Topics:

| `topic` | Daten |
|---|---|
| `reshade.uniform` | `id`, `value` |
| `reshade.technique` | `id`, `enabled` |
| `reshade.preset` | `preset` (danach folgt ein `snapshot`, weil sich alle Werte ändern) |
| `reshade.effects` | `enabled` |
| `madvr.available` | `available` (Graph gefunden/verloren) |
| `madvr.profile` | `group`, `active`, `autoselect` |
| `madvr.info` | `info` (komplett, nur bei Änderung) |

### Companion → Add-on

`{"type":"cmd","req":<int>,"cmd":"<name>", ...parameter}`

| `cmd` | Parameter | Wirkung |
|---|---|---|
| `get_snapshot` | – | sendet `snapshot` |
| `reshade.set_uniform` | `id`, `value` | setzen, zurücklesen; `ack.value` = gelesener Wert |
| `reshade.reset_uniform` | `id` | Standardwert |
| `reshade.set_technique` | `id`, `enabled` | |
| `reshade.set_effects` | `enabled` | alle Effekte an/aus |
| `reshade.set_preset` | `preset` (Pfad oder Name ohne `.ini`) | ReShade speichert vorher das alte Preset (gewollt) |
| `reshade.save_preset` | – | `save_current_preset()` |
| `madvr.activate_profile` | `group`, `profile` | `SettingsActivateProfile` |
| `madvr.autoselect_profile` | `group` | `SettingsAutoselectProfile` |
| `madvr.set_zoom` | `mode?`, `factor_x?`, `factor_y?`, `align_x?`, `align_y?`, `offset_x?`, `offset_y?`, `ar_override?` | `IMadVRCommand` |
| `madvr.osd_message` | `text`, `ms` | `IMadVRTextOsd::OsdDisplayMessage` |

Fehlercodes in `ack.error`: `not_available` (Runtime/madVR fehlt), `unknown_id`, `invalid_value`,
`timeout` (kein `reshade_present` innerhalb 2 s), `failed` (API meldete Fehler), `unknown_cmd`.

## 3. WebSocket (Companion ⇄ HA)

### Verbindungsaufbau

0. Optional: Der mDNS-TXT-Record enthält `id=<companion_id>`; HA erkennt damit bekannte Companions bei Adresswechsel.
1. Client sendet `{"type":"auth","token":"…","client":"home-assistant","protocol":1}` als erste Nachricht.
2. Server antwortet `{"type":"auth_ok","companion_id":"<stabile GUID>","companion_version":"…","protocol":1}`
   oder `{"type":"auth_failed"}` und schließt.
3. Server sendet `state` (komplett). Danach `patch` bei Änderungen.

### Server → Client

| `type` | Inhalt |
|---|---|
| `state` | `state`: `{ "addon_connected": bool, "player": {...}, "display": {...}, "reshade": {...}, "madvr": {...} }` |
| `patch` | `ops`: Liste von `{ "path": "reshade.uniforms[id=…].value", "value": … }` – siehe unten |
| `result` | `req`, `ok`, `value?`, `error?` – Antwort auf `cmd` |
| `pong` | Antwort auf `ping` |

`player`: `{ "running": bool, "state": "playing|paused|stopped", "file": "…", "position": s, "duration": s }`
`display`: `{ "width":…, "height":…, "refresh_rate":…, "hdr": bool }` (Windows-Anzeige-API)

Patch-Pfade (bewusst wenige, einfache Formen):

| Pfad | Bedeutung |
|---|---|
| `addon_connected`, `player`, `display` | ganzes Objekt ersetzen |
| `reshade`, `madvr` | ganzes Objekt ersetzen (bei Snapshot, Preset-Wechsel, Verbindungsverlust) |
| `reshade.uniform:<id>` | `value` eines Uniforms |
| `reshade.technique:<id>` | `enabled` einer Technik |
| `reshade.preset`, `reshade.effects_enabled` | Einzelwert |
| `madvr.available`, `madvr.info`, `madvr.zoom` | ersetzen |
| `madvr.profile:<group>` | `{ "active": …, "autoselect": … }` |

### Client → Server

Die Nachrichtennummer heißt wie auf der Pipe `req`; `id` bleibt den Parametern (Uniform-/Technik-ID) vorbehalten.

`{"type":"cmd","req":<int>,"cmd":"<name>", ...}` – gleiche `cmd`-Namen und Parameter wie auf der Pipe
(ohne `get_snapshot`), plus:

| `cmd` | Wirkung |
|---|---|
| `get_state` | Server sendet `state` |
| `send_key` | Notfall: `keys` (z. B. `"ctrl+j"`), per `SendInput` nur wenn MPC-HC Fokus hat, sonst `error: not_focused` |

`{"type":"ping"}` alle 30 s; ohne `pong` in 10 s gilt die Verbindung als tot.

Fehler in `result.error`: alle Pipe-Fehler plus `addon_not_connected`, `bad_request`.
