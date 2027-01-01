# IntelProfilingTools

Native C++-Werkzeuge für Windows 11 x64 zur getrennten Live-Darstellung von Intel-Telemetrie für Plattform, CPU, GPU und NPU. Das Projekt nutzt die native C-API von **Intel® Unified Telemetry** und zielt auf Panther Lake und andere unterstützte Intel-Core-Ultra-Plattformen.

## Funktionen

- Live-Tabelle in der CLI mit Temperatur, Leistung und Auslastung
- Native Win32-Live-GUI mit separater Plattform-/CPU-/GPU-/NPU-Anzeige
- Einzelner Snapshot mit `--once` oder Zeitlimits mit `--duration-sec`
- Maschinenlesbare JSON-Lines-Ausgabe auf stdout und optional in einer Datei
- Lokale Named Pipe für andere Programme, ohne Netzwerk-Listener
- Native UTL-Callbacks über `unified-telemetry.dll`, kein Parsen von Konsolentext
- Enabler-Setup mit offiziellem Intel-Download, SHA-256-Prüfung und transaktionaler Installation
- `doctor` für Voraussetzungen und Komponenten, `capabilities` für die tatsächlich verfügbaren Messgrößen
- Eigene Panther-Lake-Konfiguration statt der eingeschränkten `utmon`-Presets

Nicht vorhandene oder nicht freigegebene Sensoren werden als `n/a` beziehungsweise JSON `null` ausgegeben. Es werden keine Werte geschätzt. Unterstützt das System eine Metrik laut `utlGetCapabilities`, liefert aber aktuell kein Sample (z. B. NPU-Utilization im Idle), zeigt die Tabelle `0.0*` mit Legende; im JSON bleibt der Wert `null` und ein `supported`-Flag markiert die Unterstütztung.

## Voraussetzungen

- Windows 11 x64
- Intel Core Ultra Series 2 oder neuer; Panther Lake wird in der mitgelieferten SoCWatch-Matrix ausdrücklich aufgeführt
- Administrator-Terminal für `monitor`, `capabilities` und die Live-GUI
- Aktuelle Intel-GPU- und gegebenenfalls NPU-Treiber, bei OEM-Geräten gegebenenfalls der OEM-Treiber
- Microsoft Visual C++ Redistributable x64 für die Intel-Runtime
- CMake 3.24 oder neuer und ein C++20-Compiler, beispielsweise Visual Studio 2022

Die eigenen Projektdateien werden mit statischer MSVC-Runtime gebaut. Die dynamisch geladene Intel-Runtime verwendet weiterhin die System-MSVC-Runtime.

## Build

```powershell
cmake -S . -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Die Programme liegen danach unter `build/Release/intel-profiling-tools.exe` und `build/Release/intel-profiling-tools-gui.exe`. Die Standardkonfiguration wird nach `build/Release/config/utmon-panther-lake.json` kopiert.

Unter nicht zu Windows gehörenden Systemen baut CMake nur die plattformunabhängige Kernbibliothek und deren Tests. Die Windows-Programme und die Intel-Laufzeitumgebung sind dort nicht verfügbar.

## Schnellstart

Die Terms und Privacy Notice von Intel vor dem Download lesen: [Intel® Unified Telemetry](https://www.intel.com/content/www/us/en/developer/tools/intel-unified-telemetry.html).

```powershell
# Download und Installation der gepinnten Runtime; kein Administrator nötig
.\build\Release\intel-profiling-tools.exe setup --accept-terms

# Voraussetzungen und Komponenten anzeigen
.\build\Release\intel-profiling-tools.exe doctor

# Ab hier: Terminal als Administrator starten
.\build\Release\intel-profiling-tools.exe capabilities
.\build\Release\intel-profiling-tools.exe monitor

# Alternativ: native Live-GUI als Administrator starten
.\build\Release\intel-profiling-tools-gui.exe
```

Standardmäßig installiert `setup` die Runtime unter:

```text
%LOCALAPPDATA%\IntelProfilingTools\unified-telemetry-0.4.0
```

Ein anderes Verzeichnis kann mit `--runtime-dir PATH` gewählt werden. `INTEL_UTL_ROOT` überschreibt den Standardpfad ebenfalls.

## CLI

```text
intel-profiling-tools [monitor] [options]
intel-profiling-tools setup --accept-terms [--runtime-dir PATH] [--force]
intel-profiling-tools doctor [--runtime-dir PATH] [--format table|json]
intel-profiling-tools capabilities [--runtime-dir PATH]
```

Wichtige Monitor-Optionen:

| Option | Bedeutung |
|---|---|
| `--interval-ms N` | Anzeige- und Exportintervall von 100 bis 60000 ms, Standard 1000 ms |
| `--duration-sec N` | Nach N Sekunden beenden; 0 läuft bis Ctrl+C |
| `--avg-window-sec N` | Mittelungsfenster für die angezeigten Werte in Sekunden, 1 bis 3600, Standard 5 |
| `--once` | Einen Snapshot nach den ersten Messwerten ausgeben, Timeout 15 s |
| `--format table\|json` | Live-Tabelle oder JSON Lines auf stdout |
| `--output PATH` | Zusätzlich jede Publication als JSON Line an eine Datei anhängen |
| `--pipe NAME` | Lokaler Pipe-Name; kurze Namen erhalten automatisch `\\.\pipe\` als Präfix |
| `--no-pipe` | Named Pipe deaktivieren |
| `--config PATH` | Eigene UTL-JSON-Konfiguration verwenden |
| `--runtime-dir PATH` | Vorhandenes Intel-UT-Paketverzeichnis verwenden |

Beispiele:

```powershell
# Ein Snapshot als JSON
.\build\Release\intel-profiling-tools.exe monitor --once --format json --no-pipe

# 30 Sekunden messen und zusätzlich eine JSONL-Datei schreiben
.\build\Release\intel-profiling-tools.exe monitor --duration-sec 30 --output .\telemetry.jsonl

# Nur die lokale Pipe mit eigenem Namen
.\build\Release\intel-profiling-tools.exe monitor --pipe IntelProfilingTools.Custom
```

Die vollständige Hilfe ist über `--help` verfügbar.

## Interaktives Menü

Ohne Argumente gestartet (`intel-profiling-tools.exe`) zeigt die CLI ein Menü statt direkt zu messen:

- `E` – Enabler: Intel-Runtime installieren (mit Rückfrage zu Intels Terms), Systemcheck (`doctor`) und verfügbarer Messgrößen (`capabilities`)
- `D` – Display: Live-Telemetrie wie `monitor` (Admin-Terminal erforderlich; `Q`, ESC oder Ctrl+C führen zurück ins Menü)
- `A` – Mittelungsfenster umschalten (1/5/15/60/300 s, Standard 5 s)
- `Q`/`Esc`/`0` – Beenden

Die Menüs reagieren auf einzelnen Tastendruck ohne Enter. In allen Menüs gilt einheitlich: `0` oder ESC = zurück beziehungsweise beenden.

Die Kommandozeile bleibt unverändert nutzbar; `intel-profiling-tools [monitor] [options]` verhält sich wie bisher. Hinweis: In einem erhöhten Terminal gilt `%LOCALAPPDATA%` des administrativen Kontos, `setup` installiert die Runtime dann unter dessen Profil.

## Win32-Live-GUI

```powershell
# Als Administrator starten
.\build\Release\intel-profiling-tools-gui.exe

# Beispiel mit eigenem Intervall und JSONL-Export
.\build\Release\intel-profiling-tools-gui.exe --interval-ms 500 --output .\gui-telemetry.jsonl
```

Die GUI zeigt Plattform, CPU, GPU und NPU in vier Zeilen und aktualisiert Temperatur, Leistung und Auslastung über einen Window-Timer. Sie akzeptiert die Monitor-Optionen `--runtime-dir`, `--config`, `--interval-ms`, `--duration-sec`, `--output`, `--pipe` und `--no-pipe`. `--once` und `--format json` sind nur für die CLI vorgesehen; `--duration-sec` schließt hier nach Ablauf das Fenster. Setup, `doctor` und `capabilities` bleiben CLI-Befehle.

CLI und GUI verwenden standardmäßig denselben Pipe-Namen. Für einen parallelen Betrieb muss einer der beiden Prozesse mit `--pipe NAME` einen eigenen Namen erhalten oder mit `--no-pipe` ohne Pipe starten.

## Messwerte und Aggregation

| Domain | Temperatur | Leistung | Auslastung |
|---|---|---|---|
| Plattform | `soc-temp` | `pkg-pwr`, sonst Fallback `soc-pwr` | Nicht synthetisiert |
| CPU | Maximum aller aktuellen `core-temp`-Serien | `vccia-pwr` (IA-Domain, nicht Package) | `GetSystemTimes`-Delta |
| GPU | `dgfx-temp`, `igfx-temp` oder `gpu-temp`, falls geliefert | `vccgt-pwr` und `dgfx-pwr` | Maximum über Engine-Gruppen |
| NPU | Nur bei einer tatsächlich gelieferten NPU-Temperatur | `npu-pwr` | Maximum über Engine-Gruppen |

Für GPU/NPU wird pro Device, Metric und Engine-Deskriptor zunächst über die Prozesse summiert. Anschließend bestimmt das Maximum über die verschiedenen Engines die Domain-Anzeige. So werden 3D, Compute, Copy, Video und Neural nicht fälschlich zu einem Gesamtwert über 100 % addiert. Ein bereits aggregierter Datensatz ohne PID hat Vorrang vor der Prozesssumme.

Leistungswerte folgen derselben Gruppenlogik: Aggregat hat Vorrang vor der Prozesssumme (keine Doppelzählung), über Devices und Rails wird summiert. Die Domain-Anzeige normalisiert dabei die von UTL gemeldete Einheit (z. B. `mW` → W, `ratio` → %); unbekannte Einheiten werden unverändert übernommen und einmalig als Warning gemeldet. Die Rohmetriken im JSON-Export bleiben mit Originalwert und Originaleinheit erhalten.

Beim Start von `monitor` (CLI und GUI) wird einmalig `utlGetCapabilities` abgefragt. Die CLI wartet beim Start zudem auf die ersten Samples (max. 15 s, abbrechbar mit Q/ESC/0), bevor die erste Tabelle erscheint. Ist eine Metrik unterstützt, aber aktuell stumm, zeigt die Tabelle `0.0*` mit der Legende `* supported, currently no sample`; im JSON bleibt der Wert `null`, die Flags `temperatureCSupported`/`powerWSupported`/`utilizationPercentSupported` markieren die Unterstütztung. Die `0.0*`-Markierung erscheint erst, sobald überhaupt Daten fließen — ohne jegliche Samples bleibt die Anzeige bei `n/a`. Sobald ein echter Messwert eintrifft, hat er Vorrang. Schlägt die Abfrage fehl, bleibt die Anzeige bei `n/a`.

Die angezeigten Werte sind arithmetische Mittel über das Mittelungsfenster (`--avg-window-sec`, Standard 5 s); die Rohmetriken im JSON-Export bleiben ungemittelt. Zusätzlich zu Watt und Utilization zeigt die Tabelle kumulative Werte seit Beobachtungsstart: `Energy [Wh]` (trapezförmig aus der Domain-Leistung integriert) direkt nach `Pwr [W]` und `Util start [%]` (zeitgewichteter Mittelwert) direkt nach `Util [%]`. Im JSON heißen die Felder `energyWh` und `utilizationSinceStartPercent`.

XPU-Datensätze werden anhand des Gerätenamens als NPU oder GPU klassifiziert. Eindeutige 3D-/Copy-/Video-Metriken gelten als GPU. Nicht eindeutig zuordenbare Compute-/Neural-Geräte bleiben im Raw-Export unter `domain: "other"`, statt fehlerhaft als NPU oder GPU zu erscheinen.

Frequenzen erscheinen in der Spalte `Freq [MHz]` als `Mean/Max` über die Serien der Domain: `cpu-frequency-continuous` für die CPU (Mean und Maximum über die Kerne) und `NPU-FREQ` für die NPU. Im JSON heißen die Felder `frequencyMHzMean` und `frequencyMHzMax`.

Serien werden nach 15 Sekunden ohne Aktualisierung aus der Summary entfernt und bei neuen Callback-Daten auch aus dem Speicher gelöscht. Die UTL-Sampling-Intervalle sind laut Intel-Dokumentation Mindestintervalle, keine garantierten festen Perioden.

### Panther-Lake-Grenzen

Die Intel-Matrix listet für Panther Lake unter anderem `pkg-pwr`, `npu-pwr`, `vccia-pwr`, `vccgt-pwr`, `core-temp` und `soc-temp`. Eine dedizierte integrierte GPU-Temperatur oder NPU-Temperatur ist dort nicht aufgeführt; diese Felder bleiben daher typischerweise `null`. Die Konfiguration fordert neben `dgfx-temp` auch `igfx-temp` und `gpu-temp` an, damit Plattformen, die eine GPU-Temperatur anbieten, sie auch liefern. `dgfx-pwr` und `dgfx-temp` betreffen diskrete GPUs und sind für Panther Lake selbst nicht als unterstützt markiert.

Verbindlich ist immer die Ausgabe von `capabilities` auf dem Zielsystem. Treiber, BIOS, Virtualisierung und Windows-Sicherheitsfunktionen wie HVCI/VBS können einzelne Messgrößen zusätzlich einschränken.

Die `capabilities`-Ausgabe eines Panther-Lake-Systems mit UTL 0.4.0 listet als Temperatur-Capabilities ausschließlich `core-temp` und `soc-temp`; GPU- und NPU-Temperaturen sind dort nicht verfügbar. Auch `dram-pwr` und PCIe-Metriken fehlen in der Liste — vorhanden sind stattdessen Bandbreiten-Metriken (`ddr-bw`, `dram_reads_MB`, `dram_writes_MB`, `bandwidth_utilization_MB/s`, `npu-bw`), die bislang nur im Raw-Export erscheinen. Frequenzen liefert das System über `cpu-frequency-continuous` und `NPU-FREQ`.

## Enabler und Komponenten

`setup` lädt ausschließlich das fest gepinnte Intel-Paket von Intel herunter, prüft seinen SHA-256-Hash und extrahiert es über das in Windows 11 enthaltene `tar.exe`. Eine vorhandene Installation wird ohne `--force` wiederverwendet. `--force` akzeptiert nur ein validiertes UTL-Verzeichnis und stellt die vorherige Installation wieder her, falls der Austausch fehlschlägt.

GPU-/NPU-Treiber und das MSVC-Redistributable werden **nicht automatisch verändert oder installiert**. `doctor` zeigt ihren Status soweit zuverlässig prüfbar und die offiziellen Download-Seiten. Das vermeidet unerwünschte OEM-Treiberwechsel und stille Systemeingriffe. Details stehen in [docs/RUNTIME.md](docs/RUNTIME.md).

## Schnittstelle für andere Programme

Die Standard-Pipe heißt:

```text
\\.\pipe\IntelProfilingTools\telemetry
```

Sie ist ausschließlich lokal, lehnt Remote-Clients ab und sendet UTF-8-JSON Lines von der Anwendung zum Client. Bis zu vier Clients werden unterstützt; jeder Client erhält den letzten verfügbaren Snapshot und danach jede neue Publication. Die Schnittstelle enthält auch Rohmetriken mit Device, Engine, optionaler PID und Prozessname.

Schema, Beispielclient und Semantik stehen in [docs/INTERFACE.md](docs/INTERFACE.md).

## Projektstruktur

```text
config/                         UTL-Konfiguration für die Live-Messung
src/app/                       CLI-Parser
src/main.cpp                   CLI und Enabler-Befehle
src/gui_main.cpp               Native Win32-Live-GUI
src/telemetry/                 Modell, Mapping, Aggregation und JSON
src/platform/windows/          UTL-DLL, Setup, System-APIs und Named Pipe
third_party/intel-utl/         MIT-Header der UTL-C-API
tests/                         Plattformunabhängige Unit-Tests
docs/                          Runtime- und Interface-Dokumentation
```

## Verifikation und Grenzen

Die Unit-Tests decken Klassifizierung, Leistungs- und Temperatursummen, Prozessaggregation, 100-%-Begrenzung, Ablauf und Speicherbereinigung, JSON sowie CLI-Parsing ab. Der Windows-Workflow baut zusätzlich beide EXEs und prüft Installation und CLI-Smoke-Tests.

Ein echter Panther-Lake-Lauf benötigt die entsprechende Hardware und administrativen Treiberzugriff; er kann nicht durch einen Build auf einem Entwicklungsrechner ersetzt werden. Intel Unified Telemetry ist zum hier gepinnten Zeitpunkt eine Beta. Für Offline-Analysen und CPU-Hardwarezähler ist weiterhin Intels `ut.exe` vorgesehen; der kontinuierliche UTL-Callback liefert primär SoCWatch- und Windows-XPU-OS-Daten.

Die UTL-Header stehen unter der MIT-Lizenz, siehe [third_party/intel-utl/LICENSE.txt](third_party/intel-utl/LICENSE.txt). Für die heruntergeladene Runtime gelten die Bedingungen von Intel.
