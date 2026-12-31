# Fenstergruppen, Schließen und Andocken

Erweiterung von Auftrag 008 auf Wunsch des Inhabers. **Der deutlichste Unterschied liegt zwischen lokalem Nachrücken und kompletter Neuverteilung.** Die Zielpositionen passen, aber die Wege können sich kreuzen. Das ist eine mögliche Ursache für unruhige Übergänge. Es ist kein Nachweis für ein schwarzes Bild.

[Abspielbarer Vergleich](vergleich.html) · [Plan](plan.md) · [Zählung](counts.csv) · [Alle Fälle](cases.csv) · [Zeitreihe](trace.csv) · [Methode und Wiederholung](methode.md)

Die HTML-Datei lokal öffnen. Sie startet an der größten Überdeckung und enthält alle Daten. Links ist der aus WuYou berechnete Weg, rechts eine Gegenprobe ohne Änderung am Produkt.

## Was passiert, wenn ein Fenster geschlossen wird?

Von drei bis sechs Fenstern wurde jeweils eines entfernt. Beide Stände, 3.4.6 und 3.4.7, lieferten in den geprüften Regeln identische Ergebnisse. Die Zähler gelten pro Stand. Die unabhängig gewählten Testfälle sind keine Verteilung der Nutzung im Alltag.

| Verhalten der verbleibenden Fenster | Fälle | Davon zeitweise überdeckt | Davon über 4 % des kleineren Fensters |
|---|---:|---:|---:|
| Direkte Nachbarn füllen den Platz mit StageCloseUp | 170 | 0 | 0 |
| Komplette Neuverteilung über StageSlots | 46 | 26 | 22 |
| Zusammen | 216 | 26 | 22 |

**Reproduktion mit drei Fenstern.** Profil A, `closeMotion,3,2_A`. Großes Fenster A schließen. Übrig bleiben B mit fester Größe 480 × 360 und C mit höchstens 850 × 700 px. C bewegt sich von rechts oben nach links, während B rechts nach oben rückt. In zehn aufeinanderfolgenden Rechenschritten von 54,5 bis 109,1 ms liegen beide übereinander. Bei 84,85 ms sind es 198 × 121 px. In beiden Endlagen gibt es keine Überschneidung. Beide Fenster behalten hier ihre Größe, daher ist der Pfad über StageGlide relevant.

| Gegenprobe für denselben Übergang bei 165 Hz | Größte Überdeckung, px² | Betroffene Schritte | Größter Kantenschritt | Solldauer |
|---|---:|---:|---:|---:|
| Beide Achsen gleichzeitig | 23.958 | 10 | 45 px | 340 ms |
| Horizontal zuerst, vertikal etwas später | 0 | 0 | 45 px | 340 ms |
| Vertikal zuerst, horizontal etwas später | 104.538 | 21 | 45 px | 340 ms |

Auch in Profil D sinkt die Überdeckung von 24.477 px² auf null. In B und C ändern sich auch die Größen, daher wurde der Vergleich reiner Verschiebungen dort ausgelassen. **Keine pauschale Synchronisierung empfehlen.** Bei 1.128 Schließbewegungen mit mindestens zwei verbleibenden Fenstern ergab ein gemeinsamer Zeitverlauf für alle Fenster 376 statt 372 Fälle mit Überschneidung.

## Weitere Alltagsfälle

- **Mehrere Fenster schließen.** Je Ausgangsgruppe mit zwei bis sechs Fenstern jede nichtleere Auswahl entfernt. Die 1.128 mehrfenstrigen Endlagen der drei normalen Layoutvarianten blieben innerhalb der Fläche und überdeckungsfrei. 240 Endlagen mit nur einem Fenster verwenden eine vorgegebene gespeicherte Größe. 60 enden leer. Der echte Wiederherstellungsvorgang von Windows ist damit nicht geprüft.
- **Schnell hintereinander schließen.** Bei 331 von 744 geordneten Paaren unterscheiden sich die Endpositionen vom gleichzeitigen Schließen derselben Fenster. In Profil A mit vier Fenstern und Layout 2 ergibt erst C, dann D bis zu 1.544 px Kantenunterschied. Das kann aus dem absichtlichen Beibehalten der Plätze entstehen. Alle geprüften Endlagen blieben überdeckungsfrei.
- **Schließen beim Ausblenden der Leiste.** Bei drei Spalten das linke, mittlere oder rechte Fenster etwa 100 ms nach Beginn entfernt. Wenn wie in TendTiles erst das Ende der laufenden Bewegung abgewartet wird, beginnt das Nachrücken im Modell erst 242 bis 250 ms nach dem Schließen. Alle zwölf Endlagen passen. Der Wert ist bedingt durch die angenommene Wartezeit.
- **Eine App zeichnet langsamer.** Bei zwei Fenstern und um 240 px verschobener Trennlinie wurde die wachsende Seite bis 260 ms durch StageElastic gebremst. Bei unabhängigen Uhren entsteht eine Lücke von 153 bis 167 px statt 12 bis 18 px. Das ist ein Belastungsmodell für gemeinsam bewegte Kanten. Für direktes Ziehen verwendet WuYou auch andere Pfade. Die 228 Aufrufe von StageResize ergaben korrekte Endlagen.
- **Minimieren, Zurückholen und Wechsel.** Die 80 modellierten Kartenflüge einschließlich früher Umkehr und Schließen des ersten Fensters erreichten das vorgegebene Ziel. Die 20 regulären Kartenprüfungen behielten die erwarteten Einträge. Auch die modellierten Wechsel mit Dialog, Maximieren, Fokus, Desktopklick und Rückkehr vom Rand ergaben keine Abweichung. Siehe Grenzen der Tests in der Methode.
- **Platzmangel.** Bei 7 von 20 zusätzlichen Layouts mit Mindestgrößen 700 × 470 px überdecken sich Fenster bereits im Ziel. StageCrowded markiert alle sieben. In Profil C passen schon zwei solche Fenster weder übereinander noch nebeneinander.

## Mehrere Fenster am selben Rand

Für zwei bis sechs Fenster links und rechts blieben alle Tabs in den 40 Konfigurationen erreichbar. 160 Wechsel ohne leeren Zwischenschritt im Bewegungsmodell. Nach dem Entfernen des aktiven Fensters wählte EdgeDockLatest in 160 Fällen beim nächsten Aufruf das zuletzt genutzte verbleibende. In 560 Fällen mit entferntem verdeckten Fenster blieb das aktive bevorzugt. Es wurde kein automatisches Öffnen nach dem Schließen vorausgesetzt.

**Reproduzierbare Grenze.** Profil C bei 1366 × 768, 688 px freier Höhe und 150 % Skalierung. Bei zwölf Tabs sind die letzten zwei und bei sechzehn die letzten sechs über die sichtbare Klickfläche unerreichbar, an beiden Rändern. Das Mausrad durchläuft weiterhin alle Einträge. EdgeDockTabsAt begrenzt die Höhe auf den freien Platz, EdgeDockTabAt rechnet weiter mit 48 DIP je Eintrag. Der Test hat jede vertikale Pixelposition der Leiste geprüft.

## Für Claude

1. In PlanCloseUp und LayBeside das Ergebnis der lokalen Planung und die Wege bei Neuverteilung protokollieren. Bei einer drohenden Kreuzung prüfen, auf welcher Achse die Fenster zuerst Platz schaffen können. Die Gegenprobe betrifft ausschließlich das gezeigte Paar. Eine generelle Änderung der Bewegungsrichtung oder Dauer braucht weitere Fälle.
2. Bei kleiner verfügbarer Höhe die aktive Registerkarte in den sichtbaren Bereich nachführen und Zeichnung und Trefferprüfung mit demselben Versatz ausführen. Nach dem Schließen insbesondere den letzten Eintrag prüfen.
3. Bei unabhängig verzögerter Größenänderung prüfen, ob beide Seiten einer geteilten Kante pro Bild denselben Fortschritt verwenden. Die berechnete maximale Lücke ist kein am Desktop gemessener Abstand.
4. **Drei defensive Grenzproben.** Bei direkter Übergabe einer zusammengefassten Liste aus zwei Quellkarten kann StageMoveKeys einen Eintrag doppelt anlegen. Bei teilweise veralteten Schlüsseln kann die Funktion einen geschlossenen Eintrag wieder einsetzen. StageMergeGroups akzeptiert einen Schlüssel, der in den Eingangsmengen fehlt. Normale Aufrufer grenzen die Auswahl ein, insbesondere IconSets und LeadSet. Kein Beleg für ein tatsächlich zurückkehrendes geschlossenes Fenster. Vor Änderungen zuerst die konkreten Eingaben bei DropPlucked und Merge prüfen.

## Entscheidung nötig

Keine Änderung an Aussehen, Bedienung oder Installation vorgenommen. Falls der alternative Bewegungsweg oder eine scrollbare Tab-Leiste umgesetzt werden soll, bitte dem Inhaber die Gegenprobe und den betroffenen Fall vorlegen.
