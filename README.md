# IntelProfilingTools

Native Windows-Werkzeuge zur getrennten Darstellung von Telemetrie für Intel-Plattformen, CPU, GPU und NPU.

## Ziel

Ein C++-Projekt mit Kommandozeile, Live-Zusammenfassung und einer dokumentierten Schnittstelle zum Weitergeben von Temperatur-, Leistungs- und Auslastungswerten an andere Programme. Die Unterstützung hängt von der verfügbaren Intel-Hardware, den installierten Treibern und den jeweiligen Telemetrie-APIs ab.

## Geplanter Aufbau

- Native C++-Anwendung für Windows
- Modulare Messwerterfassung für Plattform, CPU, GPU und NPU
- CLI mit regelmäßiger Live-Aktualisierung und einmaligem Snapshot
- Maschinenlesbare Ausgabe über JSON Lines und eine lokale Named-Pipe-Schnittstelle
- CMake-Build für Microsoft Visual C++

## Status

Das Repository wird initialisiert. Die Implementierung folgt auf einem separaten Feature-Branch.
