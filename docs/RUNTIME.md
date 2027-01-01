# Runtime- und Komponenten-Setup

## Gepinnte Runtime

Das Setup verwendet Intel® Unified Telemetry for Windows x64, Paketversion `0.4.0`.

- Bezugsquelle: [offizielle Intel-Produktseite](https://www.intel.com/content/www/us/en/developer/tools/intel-unified-telemetry.html)
- SHA-256: `c9fa6f3da5b44cbd8fd69ed060a8eb8db5ebcd4a062eba6ebe403282818b5f3f`
- Maximale Download-Größe: 128 MiB
- Zielstandard: `%LOCALAPPDATA%\IntelProfilingTools\unified-telemetry-0.4.0`

URL, Version und Hash liegen gemeinsam in `src/platform/windows/runtime_setup.cpp`. Eine Aktualisierung ist eine bewusste Codeänderung: neues Paket prüfen, Hash neu berechnen und die Kompatibilität der C-API sowie der Konfiguration testen. Die Anwendung lädt zur Build-Zeit keine Intel-Bibliothek und benötigt deshalb auch vor `setup` keinen Intel-Import-LIB.

## Installation

```powershell
intel-profiling-tools.exe setup --accept-terms
intel-profiling-tools.exe setup --accept-terms --runtime-dir D:\Tools\IntelUT
intel-profiling-tools.exe setup --accept-terms --force
```

`--accept-terms` ist nur für einen echten Download erforderlich und bestätigt, dass die Intel Privacy Notice und Terms gelesen und akzeptiert wurden. Ohne dieses Flag bricht das Setup vor dem Netzwerkzugriff ab. Eine vorhandene gültige Installation wird ohne `--force` ohne Download wiederverwendet.

Der Installer führt diese Schritte aus:

1. HTTPS-Download von der festen Intel-Registrierungscenter-URL mit WinHTTP.
2. Streaming-SHA-256-Berechnung mit Windows BCrypt und Vergleich mit dem Pin.
3. Extraktion in ein prozessspezifisches temporäres Verzeichnis mit `%SystemRoot%\System32\tar.exe`.
4. Validierung von `bin/unified-telemetry.dll`, `bin/ut.exe`, `bin/utmon.exe` und `bin/configs`.
5. Verschieben des validierten Paketroots an das Ziel und Schreiben von `runtime-info.json`.

Bei `--force` wird ein vorhandenes Ziel vorher als gültiges UTL-Runtime-Verzeichnis geprüft und in ein temporäres Backup umbenannt. Schlägt Extraktion, Verschieben oder das Manifest fehl, wird das Backup nach Möglichkeit wiederhergestellt. Ein beliebiges vorhandenes Verzeichnis wird niemals rekursiv überschrieben.

## Verzeichnislayout

`--runtime-dir` und `INTEL_UTL_ROOT` zeigen auf das Paketroot, nicht auf `bin`:

```text
unified-telemetry-0.4.0/
├── bin/
│   ├── unified-telemetry.dll
│   ├── ut.exe
│   ├── utmon.exe
│   └── configs/
├── ut-vars.cmd
├── ut-vars.ps1
└── runtime-info.json
```

Die Anwendung ergänzt die DLL-Verzeichnisse `bin` und `bin/collectors/tracers` zur Laufzeit über `AddDllDirectory`. Ein vorheriges Ausführen von `ut-vars.cmd` ist daher für diese Anwendung nicht erforderlich.

## Komponenten

| Komponente | Automatischer Download | Prüfung und Hinweis |
|---|---|---|
| Intel Unified Telemetry | Ja, nur über `setup` | Dateien, DLL-Load und Versionsabfrage |
| Microsoft Visual C++ Runtime x64 | Nein | Sucht `vcruntime140.dll` und `msvcp140.dll` im Systemverzeichnis; [Microsoft-Downloadübersicht](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist) |
| Intel NPU Driver | Nein | `capabilities` und tatsächliche NPU-Metriken prüfen; [Intel-NPU-Treiber](https://www.intel.com/content/www/us/en/download/794734/intel-npu-driver-windows.html) |
| Intel Arc / Iris Xe Graphics Driver | Nein | OEM-Treiber können erforderlich sein; [Intel-Grafiktreiber](https://www.intel.com/content/www/us/en/download/785597/intel-arc-graphics-windows.html) |

Treiber werden nicht still ersetzt, deaktiviert oder deinstalliert. Unter Windows verwaltet Intel UT seine eigenen Collectors Treiber sitzungsbezogen; dafür ist ein elevated Terminal erforderlich.

## Konfiguration

Die Standarddatei `config/utmon-panther-lake.json` fordert folgende Daten an:

- `pkg-pwr`, `soc-pwr`, `vccia-pwr`, `vccgt-pwr`, `dgfx-pwr`, `npu-pwr`
- `soc-temp`, `core-temp`, `dgfx-temp`, `igfx-temp`, `gpu-temp`
- `xpu_3d_utilization`, `xpu_compute_utilization`, `xpu_copy_utilization`, `xpu_video_utilization`, `xpu_neural_utilization`
- `cpu-frequency-continuous` (socwatch), `NPU-FREQ` (level-zero)
- `is_continuous: true`, `device_filter: all`, ein Mindestintervall von einer Sekunde

Die mitgelieferten `utmon-low/medium/high`-Presets enthalten keine Temperatur-Capabilities. Die eigene Konfiguration ergänzt sie deshalb. Nicht angebotene Capabilities können von UTL übersprungen werden; fehlende Daten erscheinen als `null`.

Eigene Konfiguration:

```powershell
intel-profiling-tools.exe monitor --config D:\Config\my-utl.json
```

Alternativ setzt `IPTO_CONFIG` den Standardpfad. `capabilities` initialisiert eine UTL-Session und gibt das von Intel auf diesem System gemeldete JSON zurück. Diese Ausgabe ist die autoritative Quelle für tatsächlich verfügbare Capability-Namen.

## Diagnose

```powershell
intel-profiling-tools.exe doctor
intel-profiling-tools.exe doctor --format json
intel-profiling-tools.exe capabilities
```

`doctor` gibt 0 zurück, wenn Administratorrechte, Runtime und Config vorhanden sind; sonst 5. `monitor --once` gibt 4 zurück, wenn innerhalb von 15 Sekunden keine Samples eintrafen. Allgemeine Parse- und Laufzeitfehler verwenden 2 beziehungsweise 1.

Häufige Ursachen für fehlende Werte:

- Terminal nicht als Administrator gestartet
- GPU-/NPU-Treiber fehlt oder Task Manager zeigt ebenfalls keine Auslastung
- MSVC-Redistributable fehlt und die DLL kann nicht geladen werden
- HVCI/VBS oder eine virtuelle Maschine schränkt SoCWatch ein
- Capability ist auf dieser CPU beziehungsweise diesem GPU-/NPU-Modell nicht vorhanden
- SoCWatch liefert bei geringer Systemaktivität seltener als das konfigurierte Mindestintervall
