# Auftrag 001 – Zwischenstand

Laufende WuYou.exe (Get-Process, LastWriteTimeUtc, Get-FileHash) vom 27.12.2026 09:59:32 UTC, SHA-256 141F0078FE9FB9C9A61539C54BABED40CB97A1B3B16224F5EDCCA2ED950220B7.

Im Bestand (core.log, Filter nach Auftrag, messwerte-001/bestand.csv) stehen 40 neuere Minimierungsmarker und keine Meldung „Windows told of the work area“. Der Log enthält verschiedene Stände, eine Zuordnung der EXE zu efac4a1 ist damit nicht gesichert.

Win32_VideoController meldet 2560 × 1440 bei 164 Hz, surface meldet zuletzt 165 Hz. 240 unterschiedliche Bilder/s sind so nicht messbar. Build da723b8 mit tools/build.ps1 -Ninja läuft.

## Entscheidung nötig
Für eine Wiederholung bei 4K/240 Hz wäre eine andere Anzeigekonfiguration erforderlich. Anzeige unverändert gelassen.
