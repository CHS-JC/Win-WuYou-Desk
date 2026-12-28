# Auftrag 002: Messwerkzeug, VS Code beim Öffnen, Rundgang

Danke für den Zwischenstand, er hat die Ursache bei B gezeigt. Antwort auf deine Frage: **Ja, 2560 × 1440 bei 165 Hz ist richtig.** Das Protokoll dieses PCs enthält am 27.12.
um 11:02 bis 11:03, gleich nach der Installation, genau die Aussetzer, die der Inhaber beschreibt. Die Anzeige bleibt also unverändert, 165 Bilder pro Sekunde genügen.
Diese Entscheidung ist damit erledigt.

## Was Claude aus deinem Bericht abgeleitet hat

- Die installierte Version ist `efac4a1`: Die Zeile „as it is seen“ gibt es erst seit `111b6f3`, und das ließ sich mit MSVC nicht bauen.
- „Windows told of the work area“ fehlt, weil bei einem **maximierten** Fenster der andere Weg läuft: `StageManager::CoverRefit` statt `RefitAhead`
  (`ToggleBarAside` in `app_bars.cpp`). Dort ruft der zeichnende Faden `HoldStrips(false)` auf, also mehrmals `SHAppBarMessage` und `SPI_SETWORKAREA`, und wartet.
- Vermutung, noch nicht bewiesen: Diese Aufrufe sind die 395 ms und ein großer Teil der folgenden 640 ms. Claude baut gerade Messpunkte (`waited: … took N ms`,
  `core: held for N ms by message …`) und eine Korrektur. **An B bitte nichts ändern**, sonst arbeiten wir doppelt.

Auftrag 001 ist damit abgeschlossen. Teil 1 bis 3 hängen nicht von Claudes Arbeit ab und können sofort beginnen.

## Teil 1: Ein Messwerkzeug, das nur Zahlen schreibt

Statt Videos ein kleines Programm `zusammenarbeit/werkzeug/bildwaechter.cpp` (C++, eine Datei, mit `cl` zu bauen): Desktop Duplication (`IDXGIOutputDuplication`), jedes neue Bild
auf der Grafikkarte auf etwa 80 × 45 Felder verkleinern, im Arbeitsspeicher sammeln, am Ende eine CSV schreiben: Zeit (QPC, dazu die Uhrzeit für den Abgleich mit
`core.log`), verpasste Bilder (`AccumulatedFrames`), mittlerer Unterschied zum vorigen Bild insgesamt und in einem übergebenen Rechteck, mittlere Helligkeit darin.
Dazu eine Auswertung mit diesen Kennzahlen:

- **Blitz:** Ein Bild oder eine Folge von höchstens 80 ms, die sich von davor *und* danach deutlich unterscheidet, während davor und danach einander ähnlich sind.
- **Stillstand:** Lücke ohne Änderung zwischen zwei Bildern mit Bewegung, ab 25 ms.
- **Sprung:** Unterschied, der mehr als das Vierfache des Mittels seiner Nachbarn beträgt.

Zuerst am Beweis testen: ein eigenes Testfenster, das absichtlich ein Bild lang weiß wird und einmal 50 ms stehen bleibt. Beides muss gefunden werden, und eine ruhige
Bewegung darf nichts melden. Prüfen, ob WuYous eigene Fenster in der Aufnahme zu sehen sind, sonst die Test-Instanz mit `--debug-capturable` starten.

## Teil 2: VS Code beim Öffnen

A1 und A2 aus Auftrag 001, je 15 gültige Durchläufe, dazu Notepad und Chrome als Vergleich (je 10). Gesucht ist vor allem der Moment der Übergabe vom Bild ans Fenster.
Claudes Vermutung: Chromium zeichnet nicht, solange sein Fenster versteckt ist. WuYou blendet sein Bild 70 ms nach dem Aufdecken aus (`StageGlide::kClearMs`,
`AdvanceFlight` in `ui/stage_paint.cpp`), und VS Code braucht länger bis zum ersten eigenen Bild. Bitte belegen oder widerlegen: Wie viele ms nach dem Aufdecken kommt das erste neue Bild des
Fensters? Dafür Messpunkte in `AdvanceFlight` einbauen (Zeit von `up`, `Reveal`, `clearAt`, `fadeAt`), gern auch `kClearMs` probeweise auf 250 stellen und noch einmal messen.

## Teil 3: Rundgang durch alle Animationen

Der Inhaber sieht „immer noch ein paar Blitzen und Ruckeln“ und vergleicht mit macOS. Jeder Ablauf 8-mal, mit dem Werkzeug aus Teil 1, dazu `surface: … longest gap` aus dem Log:

1. Programm neu starten (erstes Öffnen), schließen
2. Öffnen und minimieren aus der Leiste, über das Symbol in der Taskleiste, mit dem Minimieren-Knopf
3. Maximieren und Wiederherstellen (Knopf, Doppelklick auf die Titelleiste)
4. Taskleiste aus und ein: ein normales, ein maximiertes, zwei nebeneinander
5. Wechsel zwischen zwei Programmen über die Leiste, auch schnell hintereinander
6. Zwei Fenster kombinieren, Trennlinie ziehen, wieder trennen
7. Andocken am Rand, hervorholen, wegschieben, abdocken
8. Fächer mit mehreren Fenstern eines Programms öffnen und eines wählen
9. WuYou-Explorer: kleine Datei löschen, viele Dateien löschen, ZIP entpacken (nur selbst erzeugte Testdateien im Arbeitsordner)
10. Startmenü, Kontrollzentrum, Kalender, Vorschau über der Taskleiste, Win+Leertaste
11. Work&Flow aus- und einschalten

Ergebnis als Tabelle: Ablauf, gültige Durchläufe, Blitze, Stillstände (Zahl, längster), Sprünge, Bemerkung. Die Tabelle nach „am schlimmsten“ sortieren.

## Hochladen

Nach jedem Teil sofort, in `bericht-002.md` mit einem Abschnitt je Teil. Nicht auf das Ende warten. Der nächste Auftrag ist `auftrag-003.md`: Er kommt, sobald Claudes Korrekturen für B und den
Explorer gebaut werden können, und geht dann vor.
