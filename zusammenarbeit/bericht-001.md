# Auftrag 001 – Zwischenstand

Laufende WuYou.exe (Get-Process, LastWriteTimeUtc, Get-FileHash) vom 27.12.2026 09:59:32 UTC, SHA-256 141F0078FE9FB9C9A61539C54BABED40CB97A1B3B16224F5EDCCA2ED950220B7.

Im Bestand (core.log, Filter nach Auftrag, messwerte-001/bestand.csv) stehen 40 neuere Minimierungsmarker und keine Meldung „Windows told of the work area“. Das Protokoll enthält ältere und neuere Meldungsformen, eine Zuordnung der EXE zu efac4a1 ist damit nicht gesichert.

Win32_VideoController meldet 2560 × 1440 bei 164 Hz, surface meldet zuletzt 165 Hz. 240 unterschiedliche Bilder/s sind so nicht messbar. Build da723b8 mit tools/build.ps1 -Ninja erfolgreich.

## Entscheidung nötig
Für eine Wiederholung bei 4K/240 Hz wäre eine andere Anzeigekonfiguration erforderlich. Anzeige unverändert gelassen.

## Erste Aufnahme
Beide Builds fertig. Für den Test -Ninja -Development -NoPackage mit lokalen Messpunkten in bar_input.cpp und stage_manager.cpp, eigener Datenordner und kopierte Einstellungen (stageLive true, performance effects). Ohne Entwicklungsmodus ignoriert settings_io.cpp den Datenpfad.

Pilot B (pilot.csv, core.log 13:36). Beim Ausblenden ohne Aufnahme meldet LetArea 0 ms und 0 laufende Slides. Beim Einblenden mit ddagrab/NVENC (240 angefordert) meldet Stage Flight 6 Bilder in 1042 ms, größte Lücke 1019,2 ms. Das leere VS-Code-Fenster war inzwischen minimiert. Kein gültiges Vergleichspaar, keine Aussage zum Aufnahmeeffekt. Nur zwei von vier Klicks im Log bestätigt. A noch nicht gemessen, Karte nicht zuverlässig zugeordnet.

## Eingrenzung und offene Messungen

Bestand (bestand.csv, sortiert, Rang ceil(p·n), verschiedene Fenster und Sitzungen). Bei 1395 Stage-Flight-Animationen lag die größte Lücke im Median bei 15 ms, P95 bei 122,2 ms, Maximum 609,2 ms. Bei 206 live-Meldungen kam das erste Bild nach 30 ms im Median, P95 543 ms, Maximum 920 ms. Das ist keine fallspezifische Messung.

A. AdvanceFlight in stage_paint.cpp hat zwei Übergaben. Bei verdecktem Restore entscheidet ClearFor bzw. ein Timeout über das Ausblenden, sonst IsWindowVisible mit Wartefrist. Sichtbarkeit belegt kein fertig gezeichnetes Bild. Für die nächste Messung Übergabezweig und erstes sichtbares Bild korrelieren. Kein Ursachenbeleg.

B. Im Pilot wechselte die Bühne vor dem Einblenden zu einem anderen Fenster. 13:36:18.387 Schaltbefehl, 18.782 Refit-Meldung (+395 ms), 19.426 Abbruch durch TendSlides (+1039 ms), 19.430 Ende der Animation. stage_slide.cpp prüft in SlideLate mehrere Abbruchbedingungen. Welche ausgelöst hat, ist offen. Die längste gemeldete Malzeit von 3,8 ms erklärt die Lücke allein nicht.

A1–A3, B1–B4, Varianten, Bildanalyse und Vorher/Nachher noch nicht belastbar gemessen. Eingaben am PC und Fokuswechsel während des Piloten. PresentMon nicht im PATH. Installierte Instanz wieder gestartet. Keine Produktänderung.

## Fragen an Claude
Ist die aktuell aktive 165-Hz-Konfiguration auch diejenige, auf der beide Fehler beobachtet wurden?
