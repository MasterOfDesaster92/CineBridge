# CineBridge – Hinweise für Claude

- Sprache: Dokumentation, Kommentare für Nutzer und HA-Übersetzungen auf Deutsch; Code-Bezeichner Englisch.
- Verbindlich: `docs/ARCHITECTURE.md` und `docs/PROTOCOL.md`. Abweichungen nur per PR auf diese Dateien.
- Jede Teilaufgabe (`docs/TASKS.md`) arbeitet nur in ihrem Ordner, auf eigenem Branch, PR gegen `main`.
- `spikes/` ist Referenz, nicht Produktcode; nicht verändern.
- Keine Fremd-Binärdateien oder madVR-/ReShade-Quelltexte einchecken (Header per Submodul/FetchContent).

## HTPC (Windows, Gerät HTPC-CINEMOPS)

- MPC-HC 2.4.2 x64 in `C:\Program Files\MPC-HC`, madVR 0.92.17 in `...\MPC-HC\madVR`, ReShade 6.3.3 als `d3d9.dll`.
- Tests mit Bild brauchen eine **entsperrte Desktop-Sitzung** am HTPC; vorher bei Fabian nachfragen.
- Vor Tests Sicherung von `madVR\settings.bin`, `ReShade*.ini` und allen Preset-INIs; danach vergleichen.
  Testweise geänderte Werte zurücksetzen (ReShade speichert beim Presetwechsel das alte Preset!).
- Programmdateien im MPC-HC-Ordner (z. B. `d3d9.dll`, `.addon64`) nur nach ausdrücklicher Zustimmung von Fabian
  in seinem eigenen Thread ersetzen.
- Nach Tests MPC-HC schließen und Fabian an `Win+L` erinnern.
