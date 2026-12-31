# Nachstellen der Simulation

Aus dem Repo in einer x64 Developer PowerShell für Visual Studio mit Python 3 und Git starten. Das Ausgabeverzeichnis ist ein eigener, neuer Laborordner außerhalb des Repos.

```powershell
py zusammenarbeit/simulation-008/run.py ../sim008
```

Der Generator liest 9de6a21 und 820c14a aus dem lokalen Git. Er kompiliert je einen separaten C++20-Test mit MSVC. Die erzeugten Dateien und Programme bleiben lokal. Die CSV-Dateien entstehen nach Abschluss der Prüfungen. Der Test verwendet weder Benutzerfenster noch Systemeingaben.

## Bilder

Die Testumgebung übernimmt `TakeLive`, `ShowLive`, gegebenenfalls `DrawnOf`, die Wiederfreigabe aus `StepLive`, die Konstanten und die Originalfunktionen aus `stage_empty.h`. Sie ersetzt die Bildaufnahme und GPU-Rückmeldung durch eine Warteschlange. Die Prüfung beginnt mit einem vollständigen Bild, bekanntem Vergleichsbild, ohne Rahmenversatz und mit bereits erlaubtem Inhaltswechsel. Ein Folgebild im Zielmaß kommt vier Zeitschritte nach der Probe. Zehn Schritte pro Probe. Jede Probe startet unabhängig. `uebernommen=1` bedeutet mindestens einmal als gutes Bild ausgewählt. Das garantiert keine Darstellung am Monitor. `folge_ok` prüft die Auswahl des Folgebildes. Die erste Testfassung ließ die Wiederfreigabe aus und verwarf dadurch fälschlich zwölf Kontrollen bei 3.4.6. In den Tabellen ist nur die korrigierte Fassung enthalten.

Vier Abläufe × zwei Zielhöhen (1440 und 1302) × vier Zeitpunkte × neun Bildproben = 288 pro Stand. A/B haben 2560 px Breite, C/D 1200 px. Helle Struktur mit Linien bzw. dunkle leere Fläche. Keine Aussage über die isolierte Wirkung des Farbtons. Die Zeitpunkte sind Zustände zum gezielten Aufruf der Bildwahl, keine vollständigen Windows-Abläufe.

- `moving` nach 200 ms, `target` nach 350 ms, jeweils vor der Landung. Beim maximierten Fenster wechselt ahead von wahr auf falsch. Beim freien Fenster unterscheiden sich nur die Zeiten.
- `landStart` unmittelbar nach Rücksetzen von proved auf 0, `landing` mit fünf bestätigten Bildern. Beide prüfen den Zweig landing ≥ 0. Die übrigen Zustände starten ebenfalls mit fünf bestätigten Bildern. Der letzte Prüfzeitpunkt liegt anfangs 1 ms zurück.
- `ok` ist die Kontrolle. `black`, `white`, `gray4` sind vollflächig mit Kanalwerten 0, 255 und 4. `lateBlack` ist schwarz mit zwei zusätzlichen Wartezyklen beim Lesen. `foot48/100` sind schwarze untere Zeilen, `step` hat 64 px Abweichung vom Zielmaß. `unknown` simuliert fehlende Bildmerkmale bei korrekter Größe. Keine Aussage zur Häufigkeit eines Lesefehlers.

## Bewegung

Die 62 Zeitreihen pro Stand stimmen auf die ausgegebenen Stellen überein. Daher gibt es eine gemeinsame Tabelle. Sie verwendet `TurnTo`, `SeenStep`, `StageWayOf/At`, `BarSlide`, `StageFlightStep`, `StageLength`, `StageElastic` und die Menüfedern aus dem jeweiligen Stand. Die Aufrufer sind vereinfacht. Annahmen sind normale Geschwindigkeit, ein Schritt pro Bild, kein Energiesparmodus, keine reale GPU. Das Fenster bewegt sich zwischen 1302 und 1440 px Höhe bzw. von (1100,150,2300,1050) zur Arbeitsfläche. Die Karte wechselt zwischen 2200 × 1200 und 200 × 110. Der Menüwert wird auf 200 px skaliert. Das Menü schließt nach 500 ms. Umkehr beim Schritt nahe 100 ms, dreifacher Zielwechsel jeweils nach derselben Schrittzahl.

- `normal` ist gleichmäßiger Takt. `gap100` ersetzt genau ein Intervall nahe 100 ms durch 100 ms. `notSeen` setzt die Bestätigung von 100 bis unter 200 ms aus. `slowRedraw` meldet unzureichende Abdeckung bis 260 ms an StageElastic. Diese Lasten werden vorgegeben, sie sind keine gemessenen Windows-Hänger.
- `schritt_px` ist der größte Betrag einer Änderung von x, y, Breite oder Höhe, bei Karten Mittelpunkt und Größe. `still_ms` ist der größte Abstand von Änderungen bei mehr als 1 px Restweg, beim Menü nur beim Öffnen. `dauer_ms` endet mit der rechnerischen Laufzeit bzw. beim geschlossenen Menü. `wechsel_px` misst den Positions- oder Größenversatz direkt beim Zielwechsel ohne Zeitfortschritt. Die letzten zwei Spalten zeigen die Schritte um den letzten Zielwechsel, −1 bedeutet nicht anwendbar.
- `gegenbewegung_px` ist die größte Änderung entgegen dem aktuellen Ziel je Komponente. Das geplante Federn des Menüs wird separat als Überschwingen erfasst. Kontrolliert werden die Zielwerte, die Kontinuität beim Umschalten, Gegenbewegungen, alle gültigen Kontrollbilder und Folgebilder. Keine Simulation der endgültigen Überblendung, des Desktop-Compositors oder realer App-Zeiten.
