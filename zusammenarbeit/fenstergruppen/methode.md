# Methode der Fenstersimulation

## Wiederholen

In einer x64 Developer PowerShell für Visual Studio im Repo mit Python 3 und Git starten. Einen eigenen leeren Ausgabeordner angeben.

```powershell
py zusammenarbeit/fenstergruppen/run.py ../gruppen-labor
```

Der [Treiber](run.py) extrahiert die eingebundenen Header, DockSlideAt, DockLeaveAt, zugehörige Hilfsfunktionen und Zeitkonstanten aus 9de6a21 und 820c14a. Er kompiliert das [Testprogramm](test.cpp) zweimal mit MSVC C++20. Er bricht bei ungleichen Ergebnissen, doppelten Fallkennungen oder fehlenden Spalten ab. 7.039 Zeilen pro Stand, darunter zwei als skip markierte Gegenproben. Es sind Teilergebnisse derselben Abläufe. Der Vergleich prüft die ausgegebenen Werte mit der jeweiligen Rundung. Das Programm bedient weder den Desktop noch den echten Explorer. Es liest keine Fensterdaten des Inhabers.

Die Layout-, Karten-, Übergangs- und Andockfunktionen stammen aus dem Produkt. Die umgebende Ereignisfolge, Fensterkennungen, Ein- und Austritte, die Freigabe nach Settling und gespeicherte Einzelgrößen kommen aus der Simulation. Keine realen Handles, Apps, Z-Reihenfolge, Live-Aufnahme, Transparenz, Fokusübergabe oder Prüfung des tatsächlichen Prozessendes. Die Ergebnisse von 008 zum Blitzen und zum Hänger sind davon unabhängig. Die geometrische Überdeckung zweier Rechtecke allein beweist weder einen Helligkeitssprung noch ein ungewolltes Verschwinden.

## Eingaben

| Profil | Bildschirm | Höhe mit Leiste | Skalierung | Takt | Bevorzugte Seite |
|---|---:|---:|---:|---:|---|
| A | 2560 × 1440 | 1302 | 100 % | 165 Hz | rechts |
| B | 1920 × 1080 | 980 | 125 % | 60 Hz | links |
| C | 1366 × 768 | 688 | 150 % | 60 Hz | rechts |
| D | 2560 × 1440 | 1302 | 150 % | 165 Hz | links |

X bezeichnet profilunabhängige Logik. Der Abstand zwischen Kacheln und zum Rand beträgt 12 DIP. Docktests laufen links und rechts. Ein benachbarter Monitor mit 1920 × 1080 prüft zusätzlich den Ausweichort. Bei fehlender Schiebemöglichkeit prüft der Test nur das Verbergen außerhalb der Monitore.

Layout 0 hat gleiche Ausgangsgrößen 900 × 800 und Mindestgröße 200 × 150. Layout 1 kombiniert breite und schmale Fenster mit 320 × 230 als Minimum. Layout 2 ergänzt das feste Fenster B und eine Größenobergrenze für C. Layout 3 ist die gesonderte Platzmangelprobe. Die Buchstaben im Feld fall bezeichnen Fensteridentitäten nach ihrer Eingabereihenfolge. Davon unabhängig sind die ausdrücklich dreispaltigen Fälle A links, B Mitte, C rechts.

Wenn die überlebenden Fenster zusammenrücken, prüft das Modell zuerst StageCloseUp und StageCrowded, sonst StageSlots, anschließend StageFit. Die Fensterzentren nach einem Schritt dienen der nächsten Planung. Die Reihenfolge der Eingaben ist deterministisch. Bei nur einem verbleibenden Fenster wird ein zentriertes, gespeichertes Ausgangsrechteck angenommen. Die Zeitreihe nimmt rechtzeitige Antworten und Bildbestätigungen an. Größenänderungen über 24 px folgen StageWayAt bei 400 ms mit ggf. Faktor 1,3. Kleinere Änderungen ohne Maximierung und Verschiebungen folgen StageSlideEase bei 340 ms. Das Anheben und Absenken der Leiste folgt BarSlide. Der aktive schnelle Wechsel und die Wartezeit eines langsam zeichnenden Fensters sind gesonderte Modelle.

## Spalten in cases.csv

Die ersten Spalten enthalten Profil, Typ, Startanzahl n, Fall und Ergebnis. Die vier Zusatzspalten hängen vom Typ ab. Nicht genutzte Positionen sind null.

| Typ | a | b | c | d |
|---|---|---|---|---|
| open | größte Schnittfläche in px² | Flächenbilanz der Plätze | Platzmangel | |
| close_local, close_replan, close_home, close_empty | verbleibend | bewegt | größte Schnittfläche am Ende | Flächenbilanz |
| successive | maximale Abweichung zur gemeinsamen Schließung in px | größte Endüberschneidung in px² | Flächenbilanz | |
| closeMotion, control, barOut, barIn, closeAfterBar, restoreGroup | größter Kantenschritt in px | längstes Intervall zwischen Veränderungen der gesamten Gruppe in ms | maximale paarweise Schnittfläche in px² | Schritte mit StageOverlap |
| axis | größte Schnittfläche | Schritte mit Schnitt | größter Kantenschritt | Solldauer in ms |
| barReturn | größter Rundungsfehler in px | | | |
| resize | größte Schnittfläche | Flächenbilanz | Weg der gezogenen Kante | |
| splitDelay | Sollspalt in px | größter Spalt | Zeitpunkt in ms | kleinster Spalt |
| midClose | Ereigniszeit in ms | Zeit bis zur Umordnung in ms | größter Schritt davor | größter Schritt danach |
| flight | erste Ankunft in ms | letzte Ankunft in ms | größter horizontaler Schritt bei 1000 px Weg | angekommen |
| tabs, tabStress | nicht anklickbar | kleinste Trefferhöhe in px | per Rad erreichbar | verfügbare Höhe in px |
| dockSwitch | größter Schritt beim Einfahren | Schritte mit beiden am Bildschirm | Schritte ohne Fenster | |
| dockMax | Sollzeit in ms | Startfehler | Zielfehler | |
| closeActive, closeHidden | ermittelter Index | erwarteter Index | | |
| tabStep | größter Schritt | gesamte Strecke | | |
| dockRapid | größter Schritt in px | | | |
| joinDock | bewusste Überlagerung der Gruppe durch das Randfenster in px² | | | |
| boundary | Anzahl Einträge nach Aufruf | | | |

Die Flächenbilanz vergleicht die um den Abstand erweiterten Plätze mit der erweiterten Arbeitsfläche. Negative Werte können durch die Toleranz an den Slotgrenzen entstehen. Keine Aussage über die sichtbare Fensterfläche. Erfolg bei Endlagen verlangt hier korrekte Anzahl, passende Größen, innerhalb des Arbeitsbereiches und keine paarweise Überschneidung. Die Hauptzählung bezieht sich auf die tatsächlich verbleibenden Fenster, nicht auf den Hintergrund zwischen festen Fenstern.

cross bezeichnet jede Überschneidung bis einschließlich 4 % des kleineren Rechtecks, cross4 mindestens einen Schritt darüber. Die Grenze stammt aus StageOverlap. control erprobt denselben Fortschritt aller Kanten mit 400 ms, unabhängig vom Bewegungsweg. restoreGroup prüft nur die bereits sichtbaren Fenster, der Rückflug wird separat geprüft. Beim Fall flight sind nur horizontale Bewegung und Staffelung der Karten modelliert, einschließlich Abbruch nach rund 150 ms oder Entfall des ersten Fensters nach rund 100 ms. Der Fall splitDelay verändert die Zeit der wachsenden Seite über StageElastic. Die Berechnung ist keine vollständige Simulation der Mausführung.

Die [Zeitreihe](trace.csv) gehört zum Fall A, 3, 2_A. original ist die reguläre Berechnung ab dem ersten Schritt. base wiederholt sie einschließlich des Startwerts. Bei xFirst wird die vertikale Zeit durch t − 0,8t(1 − t) ersetzt, bei yFirst die horizontale. Diese Varianten ändern nur die Versuchsdaten. Die [lokale Ansicht](vergleich.html) verwendet die 58 Punkte je Verlauf aus base und xFirst. Bei B und C im Profilfeld sind die Größen nicht konstant, daher geben die zwei übersprungenen axis-Zeilen Anfangs- und Endbreite sowie Anfangs- und Endhöhe aus.

Die Prüfungen zur Tab-Auswahl verwenden synthetische Nutzungszeitpunkte. Eine leere oder automatisch geöffnete Leiste wird nicht erzwungen. closedDuringDrag, foldedKeyList und staleMerge rufen Funktionen absichtlich direkt mit veralteten oder gruppenübergreifenden Schlüsseln auf. Die Eingaben sind durch die Oberfläche möglicherweise nicht erreichbar.
