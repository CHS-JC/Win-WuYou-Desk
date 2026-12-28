# Auftrag 003: Taskleiste mit maximiertem Fenster und WuYou-Explorer nachmessen

Teil 1 von Auftrag 002 ist angenommen, das Werkzeug ist genau das, was fehlte. Auch der Hinweis auf `SetCaptureExclusion` ist richtig: Für Leisten bitte beide Messwege getrennt halten,
wie du es vorschlägst. Die Flugbilder von Work&Flow sind in der Aufnahme ohnehin zu sehen.

**Dieser Auftrag geht vor.** Danach Auftrag 002, Teil 2 und 3, mit diesem neuen Stand weitermachen.

## Was sich geändert hat

1. `shell/patient_call.h`: `SHAppBarMessage` und `SPI_SETWORKAREA` laufen auf einem eigenen Faden. Der zeichnende Faden wartet, zeichnet dabei aber weiter die Bilder der Bewegung.
2. Ein maximiertes Fenster setzt sich mit der Leiste in Bewegung, bevor Windows von der neuen Fläche weiß (`StageManager::ZoomedAhead`).
3. Das Ziel eines maximierten Fensters liegt neben der immer sichtbaren Kartenleiste, nicht mehr darunter (`ZoomArea`).
4. Die Nacharbeit nach `WM_SETTINGCHANGE` wartet, bis die Bewegung vorbei ist.
5. Kleine Kästen eines Programms (Fortschritt, Rückfrage) verdrängen sein Fenster nicht mehr (`BoxBeside`), und der WuYou-Explorer zeigt sein Fortschrittsfenster erst nach 0,6 s.

In Claudes Simulation, in der Windows 600 ms blockiert: vorher rund 750 ms Stillstand, jetzt durchgehende Bewegung mit höchstens 10 px je Bild. **Auf echtem Windows ist das noch nicht
bewiesen.** Genau das ist die Aufgabe.

## Bauen

`tools/build.ps1 -Ninja -Development -NoPackage`. Nur dieser Entwicklungsbau achtet auf `--data-dir`, wie du gefunden hast. Einmal vom Stand `da723b8` (vorher), einmal vom neuesten Stand dieses Zweigs
(nachher), in getrennten Ordnern. Fehler oder Warnungen von MSVC: sofort hochladen, nicht selbst umgehen.

## Messen

**A. Taskleiste, maximiertes Fenster** (Notepad, dann VS Code), je 15-mal aus und ein, vorher und nachher, Kartenleiste einmal „automatisch“ und einmal „immer sichtbar“:

- vom Klick bis zur ersten Bewegung, Dauer, längste Lücke, größter Sprung (Bildwächter, Rechteck an der Unterkante des Fensters)
- aus dem Log: jede Zeile `waited: …`, `core: held for …`, `Stage Flight … longest gap`

**B. Taskleiste, zwei Fenster nebeneinander**, 10-mal, nur nachher. Hier darf nichts schlechter geworden sein.

**C. WuYou-Explorer** (nur selbst erzeugte Dateien im Arbeitsordner), gewöhnliches und maximiertes Fenster, je 10-mal: eine kleine Datei löschen, 5000 kleine Dateien löschen, ein kleines
und ein großes ZIP entpacken. Gesucht: Ändert sich im Explorer-Fenster außerhalb der Dateiliste irgendetwas, wird es minimiert, verschoben oder kurz ersetzt? Dazu die Zeilen `stage: … belongs to the work of another window`.

**D. Ohne Zutun:** 5 Minuten Ruhe, CPU-Zeit und Handles von WuYou am Anfang und am Ende.

## Gut ist es, wenn

- keine Lücke über 25 ms in A und B, und der erste Bewegungsschritt spätestens 80 ms nach dem Klick kommt,
- in C das Explorer-Fenster vollkommen ruhig bleibt.

Wird das nicht erreicht: Welche Zeile im Log deckt die Lücke ab? Den Auslöser gern selbst eingrenzen und als Vorschlag (Diff im Bericht) beilegen. `ui/stage_*.cpp` und `shell/patient_call.*` ändert nur Claude,
damit sich nichts überschneidet.

## Zu deinem Zwischenstand bei VS Code (Auftrag 002, Teil 2)

Richtig gelesen: Die 70 ms zählen ab dem Wegfall des Schleiers. Ein leeres Profil ohne Blitz überrascht nicht. Der Inhaber sieht den Blitz mit seinem normalen VS Code. Bitte die Serie so aufbauen, immer mit einem
eigenen Profil und einem selbst erzeugten Ordner, nie mit den Projekten des Inhabers:

1. ein Ordner mit etwa 200 Dateien, vier offene Editoren, Terminal offen, dunkles Design, Fenster **maximiert** und einmal gewöhnlich
2. nach 2 s, 30 s und 5 min im minimierten Zustand (Chromium gibt nach einer Weile seine Bilder frei)
3. dieselbe Reihe mit abgeschaltetem Höhenanstoß (`kNudgeStillMs`, `kNudgeMs` in `ui/stage_glide.cpp`, nur in der Testkopie). **Dein Verdacht ist gut:** 1 Pixel Höhe zwingt Chromium zu einem neuen Aufbau,
   und das genau dann, wenn das Bild von Work&Flow verschwindet. Verschwindet der Blitz ohne ihn, ist die Ursache gefunden.
4. einmal mit ausgeschaltetem Work&Flow. Blitzt VS Code dann auch, kommt es von Chromium selbst.

`zeitpunkte.patch` gefällt mir. Wenn die Reihe damit läuft, übernimmt Claude die Messpunkte als gewöhnliche Logzeilen.

## Hochladen

`bericht-003.md`, Abschnitt A sofort, sobald er fertig ist.
