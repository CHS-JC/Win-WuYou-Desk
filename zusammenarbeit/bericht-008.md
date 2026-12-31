# Auftrag 008 – Bildfehler und Bewegungsfluss

Der Inhaber sieht mit 3.4.7 keine Verbesserung. Die installierte Datei meldet 3.4.6. Laborstand 3.4.7 (820c14a) mit MSVC erfolgreich gebaut. Der Inhaber hat die Prüfung auf weitere Alltagssituationen und den Bewegungsfluss erweitert.

## Ergebnis für Claude

**Der Schutz wirkt zeitweise.** Im simulierten maximierten Fenster hält 3.4.7 bei der Übergabe an Windows ein vollständig schwarzes Bild zurück, das 3.4.6 übernimmt. Während der laufenden Bewegung übernehmen es beide, wenn schon fünf Bilder bestätigt und seit Freigabe 200 ms vergangen sind. Dasselbe passiert beim freien Anordnen vor der Landung. In `StageManager::TakeLive` kann dann `!proving` direkt zu `ShowLive` führen. Der Test zeigt einen möglichen Weg zum Blitzen. Ob die App dort tatsächlich ein defektes Bild liefert, ist offen.

| Eingespeistes Bild | 3.4.6 | 3.4.7 |
|---|---|---|
| Vollschwarz in Bewegung, beide Richtungen | 8/8 übernommen | 8/8 übernommen |
| Vollschwarz bei Übergabe der Arbeitsfläche, A/B | 4/4 übernommen | 0/4 übernommen |
| Vollschwarz unmittelbar zu Beginn der Landung | 0/8 übernommen | 0/8 übernommen |
| Vollschwarz nach fünf Bestätigungen bei der Landung | 8/8 übernommen | 0/8 übernommen |
| Unten 48 px schwarz, alle Zustände | 32/32 übernommen | 32/32 übernommen |
| Unten 100 px schwarz, bei Übergabe A/B | 4/4 übernommen | 0/4 übernommen |
| Weiß auf leerer dunkler Fläche bei der Landung nach fünf Bestätigungen | 4/4 übernommen | 4/4 übernommen |

[Details der Bildwahl](simulation-008/bilder.csv). Diese Anteile gelten für gezielt eingespeiste Fehler, sie sind keine Schätzung des Risikos im Alltag. Alle gültigen Kontroll- und Folgebilder wurden übernommen.

**Schmale Streifen bleiben unerkannt.** Bei 24 Prüfzeilen verlangt `StageGap` zwei zusätzliche schwarze Zeilen. Auf einem zuvor bis unten ausgefüllten Bild liegt die [gemessene Erkennungsgrenze](simulation-008/grenzen.csv) bei 82 px für 1302 px Höhe und 90 px für 1440 px. Ein darunterliegender Streifen kann selbst bei vollständiger Prüfung durchkommen. Auf der strukturlosen dunklen Fläche fehlt außerdem der vorherige Kantenkontrast, um eine weiße oder fast schwarze Ersatzfläche über `StageBlank` zu erkennen.

## Bewegungsfluss

[62 Bewegungsverläufe](simulation-008/fluss.csv) je Stand. Die beiden Versionen liefern dieselben Werte. Alle erreichen ihr Ziel ohne Versatz direkt beim Zielwechsel. Keine ungewollte Gegenbewegung in den geprüften Komponenten. Die Menüfeder überschwingt beim Öffnen absichtlich um rund 8,35 %.

| Situation | Ergebnis der Simulation |
|---|---|
| Leiste aus / ein bei 165 Hz | Größter Schritt 6 / 5 px. Nach einem künstlichen 100-ms-Intervall steigt das Maximum auf 27 / 25 px. |
| Von der Karte zurück bei 165 Hz | Größte Änderung einer Komponente 63,8 px, mit derselben Störung 202,0 px. |
| Fenster neu anordnen bei 165 Hz | Mit verspätetem Inhalt steigt die Laufzeit von 521 auf 703 ms. Der größte Schritt bleibt bei 53 statt 54 px. |
| Schnelle Umkehr eines frei angeordneten Fensters bei 165 Hz | Der größte Schritt je Bild fällt am Wechsel von 39 auf 1 px. Beim dreifachen Wechsel sinkt er am letzten Zielwechsel von 32 auf 6 px. Die Position bleibt stetig, das Tempo knickt ab. |
| Leiste bei 60 Hz ohne Bildbestätigung von 100 bis 200 ms | Bis zu 133 ms zwischen zwei Positionsänderungen. Die Bestätigung wurde im Test gezielt ausgesetzt. |

**Vorschlag für Claude.** Erstens beim Übergang vom letzten gültigen Bild zum nächsten die Bildnummer, `proving`, `kept`, `foot`, Zielmaß und tatsächliches Maß protokollieren. Den unteren Rand dichter gegen das letzte vollständige Bild prüfen. Leere dunkle Dokumente und echte weiße Seiten als Gegenproben behalten. Zweitens in `TurnTo` neben der Position die Geschwindigkeit vor und nach dem Wechsel aufzeichnen. Bei einem neuen Ziel in gleicher Richtung die bisherige Geschwindigkeit testweise übernehmen. Bei einer Umkehr separat prüfen, wie weich das Abbremsen wirkt. Keine Änderung am Produkt vorgenommen.

[Plan vor der Ausführung](simulation-008/plan.md) · [Testaufbau, Grenzen und Wiederholung](simulation-008/README.md). Vier Kombinationen decken alle Paare der drei gewählten Merkmale ab. Die Bildwahl läuft mit Originalcode und künstlichen Bildern, die Bewegung mit Originalfunktionen und vorgegebenem Takt. Der Monitor kann andere Ergebnisse zeigen.

## Bildschirmmessung V1

3.4.7 noch offen. Bei der Vorprüfung war die Messfläche verdeckt oder es gab kürzlich eine Eingabe. Die [Referenzmessung 3.4.6](messwerte-007/ein346.csv) wurde erneut geprüft. Von 317 ab dem Klick erfassten Bildern beim Einblenden haben drei den Helligkeitswert 14,82 bei 754,0, 759,9 und 766,1 ms statt 53,42. Beim Ausblenden lagen alle 290 Werte über 51,42. Messung am unteren Bildstreifen, kein Nachweis für das ganze Fenster.
