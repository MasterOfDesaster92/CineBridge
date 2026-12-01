# CineBridge

Home-Assistant-Steuerung für **madVR** und **ReShade** auf dem HTPC (MPC-HC): Bildformat-Profile (Zoom Control),
madVR-Statuswerte, ReShade-Presets und Shader-Parameter – mit echter Rückmeldung.

- Architektur: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- Protokolle: [docs/PROTOCOL.md](docs/PROTOCOL.md)
- Teilaufgaben: [docs/TASKS.md](docs/TASKS.md)
- Spike-Ergebnisse: [docs/spikes/BERICHT.md](docs/spikes/BERICHT.md)

| Ordner | Inhalt |
|---|---|
| `addon/` | ReShade-Add-on `cinebridge.addon64` (C++) – steuert ReShade und madVR im MPC-HC-Prozess |
| `companion/` | Windows-Companion (.NET 8) – Brücke zwischen Add-on und Home Assistant |
| `custom_components/cinebridge/` | Home-Assistant-Integration (HACS) |
| `spikes/` | Prototyp-Code und Logs der Machbarkeitstests (nur Referenz) |
