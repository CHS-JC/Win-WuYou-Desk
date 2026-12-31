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
## Teil 2 – Übergabe an VS Code (Zwischenstand)

Entwicklungsbuild mit lokalen QPC-Messpunkten in AdvanceFlight (up, Reveal und clearAt), vor DrawFlight (tatsächlicher Fade-Beginn einschließlich Gruppenwartezeit) und beim Ende. Keine Änderung der Zeitkonstanten. Leeres VS-Code-Profil, stageLive=true, performance=effects, stageAutoHide=false für gezielte WM_LBUTTONDOWN/UP auf die geprüfte Work&Flow-Karte, --debug-capturable und remoteVisible=true nur in der Testkopie. Vor und nach dem Öffnen Fensterkennung, Minimierung, Maximierung und Vordergrund geprüft.

Pilot ap1, [Zeitpunkte](messwerte-002/uebergabe.csv) aus core.log und Bildwächter. Reveal bis zum Beginn des Ausblendens 145,615 ms. clearFor war zu diesem Zeitpunkt 74,98 ms. Die 70 ms in stage_glide.h laufen ab dem Wegfall des Schleiers (StageGlide::ClearFor), nicht ab Reveal. Die Blende selbst dauert nominell weitere 110 ms (kFlightFadeMs). Im Pilot kein Blitz, kein fehlendes Update im Auswertungsfenster. Eine bloße Änderung im Rechteck belegt kein neues Chromium-Present.

Eine nachfolgende Serie r1 hatte weitgehend schwarze Messflächen und wird vollständig verworfen. Wiederholung mit zusätzlicher Bildprüfung. Offen bleiben App-Vergleiche, Zuordnung des ersten eigenen Frames und Rundgang.
### Messkontrollen

[Messpunkte als separater Patch](werkzeug/zeitpunkte.patch) für 462b8e0, mit git apply in einer Testkopie nutzbar. Es gibt keine Änderung am ausgelieferten Programm. StageGlide::StepVeils verwendet kRevealMs = 60. Nach stage_veil::Off beginnt die Zeit in clear_, dann greift kClearMs = 70. Bei Chromium prüfe ich außerdem die Höhenänderung um 1 Pixel in stage_glide.cpp (kNudgeStillMs, kNudgeMs). Noch kein Ursachennachweis.

Bildwächter --verify prüft zusätzlich 6, 48, 80 und 81 ms Blitzdauer sowie 24, 25 und 50 ms Bildabstand. Alle Grenzfälle bestanden. Exit 4 markiert eine komplett schwarze Messfläche als unbrauchbar. Der Eingabeabbruch wurde beim erneuten Test beobachtet, keine CSV angelegt.

### Leeres Profil vor 003 – Stand 462b8e0

Aus [uebergabe.csv](messwerte-002/uebergabe.csv), Messfenster vom Loslassen der Karte bis 80 ms nach dem Ende der Blende, soweit DDA Updates meldet. QPC-Spalten in ms relativ zum Loslassen, height-Spalten und first_delta relativ zu Reveal. Leere Felder = kein passendes Ereignis. Nicht mit dem neuen, gefüllten Profil zusammenlegen.

| VS Code | vollständige Logabläufe | Median Reveal bis Fade | ohne DDA-Verlust ab Reveal | Blitzkandidaten | längste Stage-Flight-Lücke |
|---|---:|---:|---:|---:|---:|
| gewöhnlich (ap1, r5a1_02, r6a1) | 15 | 138,911 ms | 3 | 0 | 71,8 ms |
| maximiert (r6a2) | 15 | 138,929 ms | 15 | 0 | 27,1 ms |

In 12 gewöhnlichen Läufen fehlen ab Reveal insgesamt 41 Updates. Damit sind diese Läufe für einen Einzelbild-Ausschluss ungeeignet. Kein Schluss auf Fehlerfreiheit. r5a1_01 ohne vollständige Logkette, r5a1_03 mit Fokusverlust und r7chrome_01 ohne gültige Aufnahme verworfen.

GetWindowRect alle ca. 5 ms (lokale *_geom.csv, QPC-Abgleich). In allen 14 gewöhnlichen Läufen mit Geometrie war die Höhe bereits 354,6 bis 381,0 ms **vor** Reveal wiederhergestellt. Maximiert keine solche Folge. Der Ein-Pixel-Anstoß fällt in dieser Reihe nicht mit der Übergabe zusammen. Der erste neue Chromium-Frame ist hinter der Überblendung aus der Bildschirmdifferenz nicht sicher identifizierbar. Nächster Vergleich nach 003 mit gefülltem Testprofil.
