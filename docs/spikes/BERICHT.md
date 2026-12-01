# CineBridge – Spike-Bericht (Abschluss, 01.12.2026)

System: MPC-HC 2.4.2 (x64), madVR 0.92.17.0, ReShade 6.3.3, RTX 5070 Ti, Konsolensitzung 3840x1606.
Testvideo: 1920x1080, 23,976 fps, 2,40:1 mit Balken (`media\test_noaudio.mp4`).

## Antworten

| Frage | Ergebnis |
|---|---|
| A1 Add-on baubar | **Ja** (MSVC, ReShade-Header v6.3.3) |
| A2 Installiertes ReShade mit "full add-on support" | **Nein** – es überspringt `.addon64` |
| A2 Add-on lädt mit Add-on-Build 6.3.3.1921 | **Ja** |
| A3 Preset-Pfad lesen | **Ja** |
| A3 Uniforms mit Name/Typ/Label/Kategorie/Items/Min/Max | **Ja**, 55 zur Laufzeit |
| A3 Wert setzen, zurücklesen, zurücksetzen | **Ja** |
| A3 Preset wechseln und zurück | **Ja**, mit Speicher-Nebenwirkung (unten) |
| B1 Laufendes madVR-Objekt erreichen | **Ja**, im Prozess über die ROT |
| B1 Dasselbe von außen (anderer Prozess) | **Nein** (`QI(IFilterGraph)` = 0x80004002) |
| B2 IMadVRInfo | **Ja** |
| B2 Profile auflisten, aktives feststellen | **Ja** |
| B2 `SettingsActivateProfile` / `SettingsAutoselectProfile` | **Ja** |
| B2 `setZoomMode` / `setZoomFactorX/Y` | **Ja** |
| C Netzprotokoll | **Ja**, Port abweichend von der Doku |
| D Tasten ohne Fokus | **Nein** |

## Spike A – ReShade

Standard-Build (installiert, 6.3.3.1924):
```
WARN | Skipped loading add-on from '...\cinebridge_spike.addon64' because this build of ReShade has only limited add-on functionality.
```
Add-on-Build:
```
INFO | Loading add-on from 'C:\Program Files\MPC-HC\cinebridge_spike.addon64' ...
INFO | Registered add-on "CineBridge Spike" v0.0.0.0 using ReShade API version 14.
```

**Mehrere Effect-Runtimes.** MPC-HC erzeugt mindestens fünf (je eine `ReShadeN.ini`). Relevant ist nur die auf dem
Fenster mit Klasse `madVR`; sie nutzte in allen Läufen `ReShade5.ini` und `JVC NZ9.ini`. Darauf nicht verlassen,
sondern nach Fensterklasse filtern.

```
reshade_present: class='madVR' client=3840x1606 preset='C:\Program Files\MPC-HC\JVC NZ9.ini'
technique enabled: nnDYKOREL_20251112
UNIFORM_COUNT nnDYKOREL_reworked_no_logo.fx = 55
UNIFORM #8 name=a6DF type=int value=2 ui_type='combo' ui_label='Rauschfilter' ui_category='EINFACHE KONFIGURATION' ui_items='AUS|gering|mittel|stark|sehr stark'
uset a6DF: before=2 requested=4 readback=4
setpreset: before='...JVC NZ9.ini' requested='...NZ9 Rauschen.ini' after='...NZ9 Rauschen.ini'   -> a6DF=3, a609=1
```
55 Uniforms (22 int, 22 bool, 11 float) in 7 Kategorien; volle Liste: `logs\uniforms_runtime.txt`. Die Datei enthält
325 Deklarationen, aktiv ist also nur ein Teil. Ein `ui_type` lautet `a8AF` (unbekannt, in der UI-Logik abfangen).

**Speicherverhalten (wichtig):**
- `set_uniform_value_*` ändert die Preset-Datei nicht sofort.
- `set_current_preset_path` **speichert vorher das alte Preset** mit allen Änderungen (`runtime_api.cpp`,
  `save_current_preset()`; praktisch bestätigt: `JVC NZ9.ini` stand danach auf `a6DF=0`). Ich habe die Datei aus der
  Sicherung wiederhergestellt; es war die einzige geänderte Zeile.
- Das Produkt muss entscheiden: Änderungen behalten, oder vor dem Wechsel die Ausgangswerte zurückschreiben.

Kompilierfehler `X3511 unable to unroll loop` für die drei nnDYKOREL-Shader erscheint in einer der Runtimes, auch mit
dem Original-Build (Log von 06:52). In der madVR-Runtime waren Technik und Uniforms vorhanden.

## Spike B – madVR im Prozess

- Beim Laden des Add-ons ist `madVR64.ax` noch nicht geladen. Ein `CoCreateInstance`-Hook wäre möglich, ist aber
  unnötig und blieb ungetestet.
- MPC-HC trägt zwei Graphen in die ROT ein; einer enthält madVR:
```
rotgraph !FilterGraph ... (MPC-HC): QI(IFilterGraph) hr=0x00000000
  filter 'madVR'  <== CLSID_madVR
  QI(IMadVRInfo) hr=0x00000000
```
- Der vorbereitete vtable-Hook wurde nicht gebraucht (nicht getestet).

IMadVRInfo:
```
version '0.92.17.0'          yuvMatrix 'TV.709'
originalVideoSize 1920x1080  arAdjustedVideoSize 1920x1080
videoCropRect (0,140,1919,939)
videoOutputRect (0,0,2855,1606)   croppedVideoOutputRect (0,3,3840,1603)
frameRate 417083 (23.9760)   refreshRate 8.4206   displayModeSize 3840x1606
hdrOutput false              exclusiveModeActive false
```
`refreshRate` 8,42 Hz bei 60 Hz Composition ist unplausibel (vermutlich Zustand nach RDP/`tscon` bzw. Display);
im normalen Betrieb mit Projektor nachprüfen. `videoOutputRect` blieb bei Zoom-Änderungen gleich;
für die Rückmeldung eignet sich `croppedVideoOutputRect`.

Profile:
```
processing\Profile Group 1:  'Format Wechsel' (O)  |  'Zoom' (U)     keine Cmdlines
activate .../Zoom           -> 1; isActive=1 autoselected=0
get reduceBigBars           -> true   (bei 'Format Wechsel': false)
autoselect ...              -> 1; autoselected=1
```
Fabians "Original" ist "Format Wechsel". Per API erscheint **kein** OSD-Hinweis (per Taste schon).

Zoom: `zx/zy 1.2` -> `(-384,-157,4224,1763)`; `zoom 50%` -> `(1440,603,2400,1003)`; zurück mit `touchInside`.
`autoDetect` hob 50% **nicht** auf.

`settings.bin` wurde nie neu geschrieben; nach Schließen des Players galt wieder der gespeicherte Stand.

## Spike C – Netzprotokoll

- 37612/43219/47815: connect timeout. mpc-hc64 lauscht auf **60562** (bei allen Starts heute gleich, undokumentiert;
  Port über den Prozess ermitteln).
- Format und CRC32 wie in `net-protocol.txt`.
```
<- hello  computerName=HTPC-CINEMOPS exeFile=mpc-hc64.exe exeVersion=2.4.2.0 exeDescr=MPC-HC (x64) exeIcon=<..>
<- hello  component='madVR' mvrVersion=0.92.17.0 gpuName=NVIDIA GeForce RTX 5070 Ti monitorName=(leer)
-> GetSettings      <- reply 134672 bytes
<- store:Chapters, store:Streams, store:GraphState="Running"
```
- **GetSettings zeigt den Live-Zustand** (Taste wie API): es ändern sich nur die `activeProfile`-Booleans und der
  Revisionszähler (Offset 8).
- Eine eigene madVR-Instanz in einem fremden Prozess sieht dagegen nur den gespeicherten Stand.
- `SetSettings` nicht getestet (schreibend).

## Spike D – Tasten

`keysOnlyIfFocused=true`, `keyDebugOsd='Ctrl+J'`.

| Methode | MPC hat Fokus | anderes Fenster hat Fokus |
|---|---|---|
| SendInput U / O / Strg+J | wirkt | wirkt nicht (U landet im anderen Fenster) |
| PostMessage Haupt-/madVR-Fenster | wirkt nicht (U, O) | wirkt nicht (U, O, Strg+J) |
| SendMessage Haupt-/madVR-Fenster | madVR-Fenster: wirkt nicht | wirkt nicht (U, Strg+J) |

Nicht jede Kombination getestet. Dass `keysOnlyIfFocused` die Ursache ist, ist eine Vermutung (nicht umgestellt).
Das andere Fenster war ein eigenes Testfenster, nicht Kodi.

## Empfehlung für die Architektur

1. **Ein ReShade-Add-on als einziger Agent im Player** (benötigt den Add-on-Build dauerhaft): ReShade-API für Shader
   und Presets, ROT -> madVR für Info, Profile und Zoom. Keine Tasten, kein Fokus nötig.
2. ReShade-Aufrufe im `reshade_present` der madVR-Runtime; madVR-Aufrufe auf eigenem MTA-Thread.
3. madVR-Referenz nicht über das Ende der Wiedergabe halten; bei Dateiwechsel neu über die ROT suchen
   (**Dateiwechsel, Vollbildwechsel, HDR und längere Laufzeit sind ungetestet**).
4. Netzprotokoll als optionale, unabhängige Kontrolle der Rückmeldung.
5. Die Strg+J-Werte nur teilweise über `IMadVRInfo` verfügbar (keine Queues, Dropped Frames, Renderzeiten in den
   dokumentierten Feldern).
6. Das Add-on braucht für HA noch einen Kanal nach außen (nicht Teil der Spikes).

## Auffälligkeit

Beim ersten Wertetest endete MPC-HC um 07:32:44 etwa 36 s nach dem Start. ReShade protokollierte ein geordnetes
Beenden, kein Absturzbild im Ordner. Ich hatte kein Schließen geschickt; Ursache unbekannt. In den folgenden Läufen
trat es nicht auf.

## Zustand des Systems

- Original-`d3d9.dll` (6.3.3.1924, SHA256 `ADDD7847…162F`) zurückkopiert.
- Test-Add-on entfernt; `settings.bin`, alle ReShade-INIs und Presets entsprechen der Sicherung.
- `ReShade.log` wurde durch die Testläufe überschrieben; MPC-HC kann die Testvideos in "Zuletzt geöffnet" führen.
- Heruntergeladen: ReShade-Quellcode v6.3.3 (`ext\reshade`) und `ReShade_Setup_6.3.3_Addon.exe`
  (`download-reshade-073103\`, gleiches Signaturzertifikat wie die installierte DLL; Setup nicht ausgeführt, nur
  `ReShade64.dll` entpackt). Nichts installiert.

## Code und Belege

`addon\cinebridge_spike.cpp` (A+B), `probe\madvr_probe.cpp`, `probe\rot_probe.cpp`, `netclient\Program.cs` (C),
`keys\keys.ps1`, `keys\focuswindow.ps1` (D), `logs\addon_run*.log`, `logs\*.png`, `backup\`.
