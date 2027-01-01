# Telemetrie-Schnittstelle

## Transporte

Jede Publication aus der CLI oder Win32-GUI ist ein vollständiger Snapshot als eine UTF-8-JSON-Zeile. Drei Transporte verwenden dasselbe Schema:

1. **Named Pipe:** Standard `\\.\pipe\IntelProfilingTools\telemetry`
2. **stdout:** `monitor --format json`
3. **Datei:** `monitor --output PATH` hängt JSON Lines an

Die Named Pipe ist ein lokaler Outbound-Stream von der messenden Anwendung zum Client. `PIPE_REJECT_REMOTE_CLIENTS` ist gesetzt; es gibt keinen TCP- oder HTTP-Listener und keinen Eingabebefehlskanal. Bis zu vier Clients werden unterstützt. Ein neuer Client erhält den zuletzt publizierten Snapshot, sofern bereits einer existiert, danach alle neuen Snapshots. Es gibt kein Historie-Replay.

Jeder Client hat einen eigenen Writer-Thread. Ein blockierender Client stoppt deshalb weder die Messung noch andere Clients. Clients müssen trotzdem regelmäßig lesen. Die Pipe und die Datei enthalten nur das definierte JSON; diagnostische Ausgaben nativer Collectors können auf dem Konsolenstrom erscheinen und sind für die maschinenlesbare Verarbeitung nicht maßgeblich.

## Schema `1.0`

```json
{
  "schemaVersion": "1.0",
  "sequence": 42,
  "timestampUtc": "2026-01-02T03:04:05Z",
  "runtime": {
    "name": "Intel Unified Telemetry",
    "version": "0.4.0"
  },
  "domains": {
    "platform": {
      "temperatureC": 50.0,
      "powerW": 15.2,
      "utilizationPercent": null
    },
    "cpu": {
      "temperatureC": 72.0,
      "powerW": 7.1,
      "utilizationPercent": 33.0
    },
    "gpu": {
      "temperatureC": null,
      "powerW": 4.2,
      "utilizationPercent": 70.0
    },
    "npu": {
      "temperatureC": null,
      "powerW": 1.8,
      "utilizationPercent": 60.0
    }
  },
  "metrics": [
    {
      "name": "pkg-pwr",
      "domain": "platform",
      "kind": "power",
      "device": "Package 0",
      "descriptor": "",
      "unit": "W",
      "value": 12.48,
      "pid": null,
      "processName": null,
      "timestampNs": 1767323045000000000,
      "durationNs": 2000000000
    }
  ],
  "warnings": []
}
```

Die tatsächliche Ausgabe ist kompakt und beendet mit genau einem Newline pro Snapshot.

### Felder

| Feld | Bedeutung |
|---|---|
| `schemaVersion` | Version dieses Exportschemas, aktuell `1.0` |
| `sequence` | Fortlaufende Nummer ab 1 pro messendem Prozess |
| `timestampUtc` | Erstellungszeit des Snapshots als UTC, Format `YYYY-MM-DDTHH:MM:SSZ` |
| `runtime.version` | Von der geladenen `unified-telemetry.dll` gemeldete Version |
| `domains.*.temperatureC` | Domain-Temperatur in °C oder `null` |
| `domains.*.powerW` | Domain-Leistung in Watt oder `null` |
| `domains.*.utilizationPercent` | Auslastung von 0 bis 100 oder `null` |
| `domains.*.temperatureCSupported` | `true`, wenn die Temperatur-Capability laut `utlGetCapabilities` unterstützt wird |
| `domains.*.powerWSupported` | `true`, wenn die Leistungs-Capability laut `utlGetCapabilities` unterstützt wird |
| `domains.*.utilizationPercentSupported` | `true`, wenn die Auslastungs-Capability laut `utlGetCapabilities` unterstützt wird |
| `domains.*.energyWh` | Kumulierte Energie seit Beobachtungsstart in Wattstunden oder `null` |
| `domains.*.utilizationSinceStartPercent` | Zeitgewichtete mittlere Auslastung seit Beobachtungsstart in Prozent oder `null` |
| `domains.*.frequencyMHzMean` | Mittlere Frequenz der Domain-Serien in MHz oder `null` |
| `domains.*.frequencyMHzMax` | Maximale Frequenz der Domain-Serien in MHz oder `null` |
| `domains.*.frequencyMHzSupported` | `true`, wenn eine Frequenz-Capability laut `utlGetCapabilities` unterstützt wird |
| `metrics` | Aktuelle, noch nicht abgelaufene Rohserien einschließlich nicht eindeutig zuordenbarer `other`-Metriken |
| `warnings` | Laufzeit-, Callback-, Pipe- und Einheiten-Warnungen (unbekannte UTL-Einheiten); fehlende Warnungen bedeuten nicht, dass jeder Sensor vorhanden ist |

`null` bedeutet „aktuell nicht verfügbar“, nicht 0. Das kann fehlende Hardware, Treiberrechte, eine nicht unterstützte Capability oder eine seit mehr als 15 Sekunden nicht aktualisierte Serie bedeuten.

Die Domain-Summen (`temperatureC`, `powerW`, `utilizationPercent`) sind auf °C, Watt und Prozent normalisiert: Die von UTL gemeldete `unit` wird dabei ausgewertet (z. B. `mW` → W, `ratio` → %). Unbekannte Einheiten werden unverändert übernommen und einmalig als Warning gemeldet. Die Rohmetriken unter `metrics` bleiben dagegen unverändert mit Originalwert und Originaleinheit. Ist ein Domain-Wert `null`, aber das zugehörige `supported`-Flag `true`, wird die Capability unterstützt, lieferte aber zuletzt kein Sample (z. B. im Idle); die CLI-Tabelle zeigt in dem Fall `0.0*` statt `n/a`.

### Rohmetriken

| Feld | Bedeutung |
|---|---|
| `name` | UTL-Capability-Name, beispielsweise `npu-pwr` |
| `domain` | `platform`, `cpu`, `gpu`, `npu` oder `other` |
| `kind` | `power`, `temperature`, `utilization` oder `other` |
| `device` | Von UTL gemeldeter Device-/Entity-Name |
| `descriptor` | Engine oder weitere UTL-Differenzierung, beispielsweise `Compute` |
| `unit` | Von UTL gemeldete Einheit (Rohwert, siehe Normalisierung oben) |
| `value` | Numerischer Messwert; nicht finite Werte werden als `null` exportiert |
| `pid` | Prozess-ID bei prozessbezogenen XPU-Daten, sonst `null` |
| `processName` | Prozessname, sofern geliefert, sonst `null` |
| `timestampNs` | UTL-Zeitstempel in Nanosekunden, sofern vorhanden |
| `durationNs` | UTL-Sample-Dauer in Nanosekunden, sofern vorhanden |

Die Summary und die Rohmetriken haben unterschiedliche Zwecke: Die Summary verdichtet, während `metrics` die Herkunft und Prozesszuordnung nachvollziehbar hält. Prozessnamen und PIDs können über die lokale Pipe sichtbar werden; die Pipe sollte deshalb wie andere sicherheitsrelevante lokale IPC-Endpunkte behandelt werden.

## Python-Client

```python
import json

PIPE = r"\\.\pipe\IntelProfilingTools\telemetry"

with open(PIPE, "r", encoding="utf-8", newline="\n") as pipe:
    for line in pipe:
        snapshot = json.loads(line)
        domains = snapshot["domains"]
        print(
            snapshot["sequence"],
            domains["cpu"]["temperatureC"],
            domains["gpu"]["powerW"],
            domains["npu"]["utilizationPercent"],
        )
```

Ein eigener Pipe-Name wird serverseitig mit `monitor --pipe NAME` gesetzt. Ein kurzer Name wie `IntelProfilingTools.Custom` wird zu `\\.\pipe\IntelProfilingTools.Custom` erweitert.

## Datei auswerten

```powershell
Get-Content .\telemetry.jsonl -Wait | ForEach-Object {
    $sample = $_ | ConvertFrom-Json
    $sample.domains.npu
}
```

## Aggregationsregeln

- Plattformleistung verwendet `pkg-pwr`; `soc-pwr` ist nur ein Fallback und wird nicht zusätzlich addiert.
- CPU-Temperatur ist das Maximum über die aktuellen Core-Serien.
- GPU-Leistung addiert die aktuellen `vccgt-pwr`- und `dgfx-pwr`-Serien.
- Pro GPU-/NPU-Engine werden Prozesswerte summiert. Ein Datensatz ohne PID wird als bereits aggregierter Wert bevorzugt.
- Die Domain-Auslastung ist das Maximum der Engine-Gruppen und wird auf 0–100 % begrenzt.
- CPU-Auslastung kommt aus aufeinanderfolgenden `GetSystemTimes`-Aufrufen; sie wird nicht aus Package-Power geschätzt.
- Nach 15 Sekunden ohne Update wird eine Serie nicht mehr in der Summary berücksichtigt.

Eine Änderung an bestehenden Feldern mit anderer Bedeutung erfordert eine neue `schemaVersion`. Additive optionale Felder können innerhalb einer kompatiblen Erweiterung ergänzt werden; Clients sollen unbekannte Felder ignorieren.
