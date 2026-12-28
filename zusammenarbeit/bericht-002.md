# Auftrag 002 – Windows-Labor

## Teil 1 – Bildwächter

Stand 462b8e0, Windows, 2560 × 1440, Compositor 165 Hz. Im x64 Native Tools Prompt im Werkzeugordner gebaut mit `cl /nologo /std:c++20 /EHsc /O2 /W4 /WX bildwaechter.cpp`. Aufruf `bildwaechter neu.csv 3 400 250 1200 700` für drei Sekunden, x/y/Breite/Höhe in physischen Pixeln des Hauptmonitors. Ausgabe nur in eine neue Datei. Exit 3 bei Eingabe oder unter 120 s Ruhe. Desktop Duplication liefert LastPresentTime (QPC), keine Mausbilder. Zwei 80 × 45 Raster aus GPU-Mittelwerten für Bildschirm und Rechteck bleiben im RAM. CSV enthält ausschließlich skalare Messwerte. missed = max(AccumulatedFrames − 1, 0). Ein fehlender Frame ist nicht rekonstruierbar.

`bildwaechter --verify` hat fünf synthetische Fälle bestanden (ruhig, Einzelblitz, Pause, zu lange Abweichung, dauernder Helligkeitssprung). `bildwaechter --test probe2.csv` mit eigenem DwmFlush-Testfenster ergab [beweis.csv](messwerte-002/beweis.csv).

| Prüfung | Beobachtung |
|---|---|
| Gleichmäßige Bewegung nach Anlauf bis vor Weiß | 0 Meldungen in 152 Messpunkten |
| Einmal Weiß | genau 1 Bild, Helligkeit 254,93, Dauer 5,875 ms |
| 50 ms Zeichnen ausgesetzt | 60,428 ms Abstand der bewegten Bilder einschließlich Bildtakt |
| Vollständiger Lauf | 315 Zeilen, 6 fehlende Updates ausschließlich vor dem ersten Messpunkt, 2 Sprungindikatoren außerhalb der ruhigen Prüfstrecke (Anlauf und Wiederanlauf) |

Kennzahlen sind Kandidaten im Rechteck. RGB-Abstand ist der mittlere absolute Kanalunterschied (0–255). Blitz bei mindestens 6 Abstand zu beiden Seiten, Rückkehr auf höchstens 30 % der kleineren Flanke innerhalb 80 ms. Stillstand bei mindestens 25 ms zwischen Änderungen ≥0,35, Sprung bei Änderung ≥0,35 und mehr als vierfachem Nachbarmittel. Gewollte Pausen zwischen Bedienhandlungen ausklammern.

Sichtbarkeit geprüft mit lokalem Wechselfeld (Grau 48/192) unter der Leiste, ROI 1040/1355/480/32. Mit --debug-capturable allein schwankt die Helligkeit (bar1.csv lokal, 73 Zeilen, 46,25 bis 108,53). SetCaptureExclusion in render/capture.cpp schließt weiter aus Desktop Duplication aus. Mit remoteVisible=true in der Testkopie blieb die Leiste konstant bei 174,77 (bar2.csv lokal, 155 Zeilen). core.log 13:50:30 bestätigt diesen Modus. Er ändert den Glashintergrund. Deshalb beide Messwege trennen. Keine Änderung der installierten Einstellungen.
