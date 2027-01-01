# Bericht 011 – Fensterbewegungen in 3.4.11 am 1. Januar 2027

**Beim Aufteilen und Wiedervergrößern macht die rechte Außenkante einen Umweg von rund 1.150 px. Außerdem überlagern sich beim Größenwechsel zwei unterschiedlich angeordnete Fensterinhalte.** Das passiert auch beim Ein- und Ausblenden der Leiste. Der erste Befund ist mit den Originalfunktionen reproduzierbar. Beim zweiten ist die genaue Stelle der Bildübergabe noch offen.

Zwei vom Inhaber bereitgestellte Aufnahmen, A mit 20,70 s und B mit 21,97 s. Beide mit 2558 × 1438 px und 30 Bildern/s. [Zeitmarken und Messwerte](messwerte-011/video.csv). Gezählt ab Bild 0, Positionen relativ zum Video. Aus dem lokalen core.log, 09:12:36,455 Ortszeit, letzte Versionszeile vor beiden Aufnahmen: `core: WuYou 3.4.11`. Die Aufnahmen, Fensterinhalte und Rohprotokolle bleiben lokal.

## 1. Die gemeinsame Außenkante geht verloren

**Nachstellen.** Einen Browser allein in der Arbeitsfläche öffnen. Ein Dateifenster aus der Leiste links daneben ziehen. Danach das linke Fenster zur Leiste minimieren. Der Browser bleibt rechts und soll wieder die Fläche ausfüllen. Den Versuch mit dem Dateifenster rechts wiederholen.

| A | Beobachtung |
| --- | --- |
| 3,20 → 3,50 → 4,13 s | Beim Einfügen links läuft die rechte Außenkante des Browsers von x≈2542 auf 1400 und zurück auf 2540. Rechts liegt kurz fast die halbe Arbeitsfläche frei. |
| 5,30 → 5,63 → 6,03 s | Beim Minimieren links geht die Kante von 2540 über 1390 auf 2542. Das verbleibende Fenster fährt erst nach links, dann wächst es zurück nach rechts. |
| 8,37–9,10 s | Spiegelprobe mit dem Browser links. Hier bleibt die linke Außenkante nahe x=18. Die Bildüberlagerung aus Punkt 2 tritt trotzdem auf. |
| 16,67–16,83 s | Erneutes Minimieren links. Von Bild 500 auf 501 versetzt sich der Anfang des Browserlogos um 702 px. In Bild 505 liegt die rechte Kante bei 1407. Vor 501 sind die verkleinerten Bilder 489–500 identisch. Der Mitschnitt allein trennt einen ausgelassenen Animationsbeginn nicht von einer Aufnahmelücke. |

**Ursache der großen Richtungsumkehr nachgerechnet.** In `native/core/ui/stage_way.h` wählt `StageWayOf` bei gleichzeitiger Änderung von linker Kante und Breite zwei Phasen. Bei gleicher rechter Kante entkoppelt `StageWayAt` damit zwei Größen, deren Summe konstant bleiben sollte. In der spiegelverkehrten Anordnung bleibt die linke Kante gleich und der Fall entfällt.

Gegenprobe mit MSVC, unverändertem Header aus 05cac25 und jeweils einem Rechteck. Volle Fläche (18,18,2542,1302), rechte Hälfte (1289,18,2542,1302), linke Hälfte (18,18,1271,1302). Je Richtung bei t=i/10000 von 0 bis 1 zunächst `StageWayAt(w, StageWayOf(span), t)`, dann `StageWayAt(w, StageWay{}, t)`. Größter Abstand der jeweils gemeinsamen Außenkante im normalen Pfad rechts **1153 px**, links **0 px**, vorwärts wie rückwärts. Beim gemeinsamen Fortschritt beider Größen jeweils **0 px**, Start und Ziel identisch. Das ist eine isolierte Geometrieprobe, kein Test der kompletten Gruppe.

**Vorschlag für Claude.** Eine unveränderte Außenkante während der Bewegung festhalten. Dazu auch den vertikalen Fall mit festem unteren Rand prüfen. Bei gemeinsam geplanten Gruppen testen, ob sich Lücken oder Überschneidungen zur Nachbarkante ergeben. Der Zweiphasenweg anderer Fenster muss dafür nicht pauschal entfallen.

## 2. Doppelbilder im Browser nach dem Anordnen und Minimieren

In A sind bei **4,03–4,10 s** Teile des alten Logos am rechten Fensterrand und das bereits neu zentrierte Logo gleichzeitig zu sehen. Bei **6,07 s, 9,03–9,07 s und 17,27 s** sind ebenfalls zwei Fassungen sichtbar. Der Versatz beträgt etwa **635 px**. Das entspricht ungefähr der halben Breitenänderung von 2524 auf 1253 px. Beispiel Bild 182, linke Logokanten x≈443 und 1078. Auch das Suchfeld erscheint doppelt.

Beim Einfügen links und rechts meldet der Browser um 09:19:13,954 und 09:19:19,100 `its frames do not come`, danach jeweils `its new look did not come`. Beim Minimieren des Dateifensters um 09:19:15,641 und 09:19:26,841 erscheint beim Browser dagegen `it does not go beside the screen`, danach `its new look came on the way`. Das Doppelbild betrifft also beide Varianten des Ersatzbilds. Das Protokoll nennt hier jeweils Minimieren. Ein Schließen der App ist damit nicht belegt.

## 3. Inhalt springt beim Wechsel der Leiste, auch mit drei Fenstern

**Nachstellen.** Zwei Fenster nebeneinander, rechts ein Fenster mit unten ausgerichtetem Inhalt. Die Leiste mehrmals ein- und ausblenden. Dann links zwei Fenster stapeln, unten den Browser, rechts das andere Fenster über die ganze Höhe. Erneut mehrfach umschalten, auch während die vorige Bewegung endet.

- **B mit zwei Fenstern.** Bei 4,03 → 4,07 s springt eine markante Farbfläche rechts von y≈322 auf 172. Bei 5,00 s ist derselbe Bereich gleichzeitig bei 162 und 318 sichtbar. Auch die zweite Fläche darunter ist doppelt. Wiederholung bei 5,97 s. Bei 6,87 → 6,90 s wechselt die obere Kante von 162 auf 318. Das sind 156 px, genau der Unterschied der protokollierten Arbeitshöhen 1284 und 1440 px.
- **B mit drei Fenstern ab etwa 13,77 s.** Beim Ausblenden wandert das Suchfeld links unten erst nach unten und dann wieder hoch. Seine helle Oberkante liegt bei 15,03 s bei y≈1380, ein Bild später bei 1304. Dasselbe Muster bei 17,10–17,17 und 18,73–18,80 s mit 72 px Rückweg. In den Zwischenbildern 514 und 563 stehen zwei Browserlogos übereinander. Gleichzeitig sind rechts die Inhalte erneut um 156 px versetzt doppelt sichtbar.
- **Gegenrichtung.** Beim Einblenden in der Dreiergruppe springt die rechte Farbfläche bei 16,27, 18,10 und 19,43 s um 150–152 px nach oben. Der Effekt ist nicht auf ein einzelnes Programm beschränkt.

**Diagnose.** Die Außenkante und das Layout innerhalb des Fensters getrennt verfolgen. Bei der Dreiergruppe wechselt laut Protokoll das Dateifenster oben links auf ein Ersatzbild. Die Doppelkonturen treten auch in den beiden anderen Fenstern auf. In `stage_slide.cpp` führen `PaintSlide` und in `stage_follow.cpp` auch `PaintLive` zu `PaintLooks`. Bei gültiger alter und neuer Darstellung können über `StageLookOver` beide Layouts gleichzeitig erscheinen. Zusätzlich die Freigabe über dem echten Fenster bei fehlendem neuem Bild prüfen. Für einen Vergleich die Gewichte beider Bilder, Größen und Freigabe pro Bild protokollieren. Eine Gegenprobe mit nur einer sichtbaren Inhaltsfassung bei stark abweichendem Layout sollte sowohl Doppelkonturen als auch einen möglichen harten Sprung bewerten.

## Einordnung und Messgrenzen

In B stehen elf Änderungen der vorgesehenen Fläche im Protokoll. Zehn Windows-Aufrufe haben jeweils Anfang und Ende, Dauer laut Log 0–3 ms. Zwischen 09:20:21,691 und 09:20:22,277 wird die Richtung erneut gewechselt, bevor die nächste Übergabe beginnt. Kein offener Aufruf, kein `did not come within` in den beiden Ausschnitten. Die längsten protokollierten Bildabstände von Stage Flight bei den Leistenbewegungen betragen 7,8–9,9 ms. Kein vollständig schwarzes oder weißes Bild im Mitschnitt. Kurze lokale Blitze zwischen aufgenommenen Bildern bleiben möglich. Die Ursache des früheren Hängers ist damit nicht abschließend geprüft.

**Methode.** Zeitstempel aller 621 und 659 Bilder mit ffprobe geprüft. Lokale Sichtung und Helligkeitsvergleich über die gesamte Folge, Detailmessungen in Originalauflösung. A rechts stärkster durchgehender Helligkeitswechsel zwischen benachbarten Spalten in y=200–1099, Logo über helle Bereiche in y=402–539. B rechts mittlerer Blauwert minus Rotwert über x=1970–2459 größer als 13, links unten heller Suchfeldbereich über x=340–899. Zwei Positionswerte in einer CSV-Zeile bezeichnen gleichzeitig sichtbare Fassungen. Die Protokollzeiten sind nach Ereignisfolge zugeordnet, keine Synchronisation auf einzelne Bilder.

**Stand zu Auftrag 011.** Separater MSVC-Entwicklungsbau 05cac25 mit `tools/build.ps1 -Ninja -Development -NoPackage` abgeschlossen, Dateiversion 3.4.11. Die Installation war bei der Prüfung aktiv und der konfigurierte Explorer-Modus stand auf `off`. Die zehn Start-/Beenden-Läufe und die 30 Wechsel mit zwei Fenstern wurden deshalb ausgelassen. Die beiden Aufnahmen stammen aus der Nutzung des Inhabers.

## Entscheidung nötig

Vor Änderungen am sichtbaren Bewegungsablauf bitte die Gegenprobe mit fester Außenkante und die Alternative zur Überblendung dem Inhaber vorlegen. Keine Änderung an Programm, Installation oder Einstellungen vorgenommen.
