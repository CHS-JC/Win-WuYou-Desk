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

## Bildschirmmessung V1 am 31.12.2026

**Kein dunkles Bild im Messstreifen, aber 91 ms Stillstand mitten im Einblenden.** Ein gültiger Lauf. Der zweite blieb beim Beenden hängen und ist aus der Bildauswertung ausgeschlossen. Der dritte entfiel. Diese Stichprobe genügt nicht, um gelegentliches Blitzen auszuschließen.

| `core: WuYou 3.4.7` · [F347V101](messwerte-008/v1werte347.csv) | [aus](messwerte-008/aus347.csv) | [ein](messwerte-008/ein347.csv) | [3.4.6 aus / ein](bericht-007.md) |
|---|---:|---:|---|
| Kante läuft zurück | Nein, 0 px | Nein, 0 px | Nein / nein |
| Dunkler Einbruch ab Klick | 0 von 344 | 0 von 309 | 0 von 290 / 3 von 317 |
| Längster Stillstand der Kante unterwegs, ms | 12,3 | **91,0** | 12,3 / 24,9 |
| Größter Schritt, px | 6 | **14** | 6 / 5 |
| Kante in Ruhe nach, ms | 295,0 | 364,9 | 296,3 / 348,0 |
| Arbeitsfläche an Windows gemeldet, ms ab Klick | 307–674 | 388–709 | 313–614 / 352–747 |
| Größte Bildlücke [Stage Flight](messwerte-008/log347.csv), ms | 118,3 | 92,0 | 109,5 / 131,0 |

**Für Claude.** Ein bei 219,5169 bis 304,2834 ms durchgehend y=1334 in 15 aufeinanderfolgenden Desktop-Bildern. Bei 310,5610 ms springt die Kante auf y=1320. Kein ausgelassenes Bild ab dem Klick. Der Aufruf zur Arbeitsfläche beginnt erst rund 78 ms nach dem Sprung. Die Stage-Statistik meldet 92 ms als längste Lücke, aber ohne Einzelzeitpunkt. Die Gleichzeitigkeit mit diesem Sprung ist daher nicht belegt. Aus liegt die protokollierte 118-ms-Lücke bei 440–558 ms, nach Ende der Bewegung. Nächste Diagnose für Ein bitte im Bereich 220–311 ms vor LetArea ansetzen.

**Messmethode.** 165 Hz, normales Explorer-Verhalten, maximiertes einfarbiges Laborfenster, keine laufenden Stapelproben. Wie in 007 unten rechts 36 × 240 px ab y=1200, x=2493 aus und 2500 ein. Auswertung mit `py zeit008v1.py F347V101`, `py werte008v1.py F347V101` und `py dunkel008.py F347V101`. Der feste Helligkeitswert 53,42 aus 007 passte nicht mehr zum Hintergrund. Für die Endpunkte wurden die stabilen Mediane vor Klick und in den letzten 300 ms geprüft. Aus 77,73 → 90,45, ein 90,45 → 78,26. Beide Verläufe bleiben innerhalb dieser Grenzen, kein gegenläufiger Helligkeitssprung über 3 Einheiten. Auch unter die alte Grenze von 51,42 fiel kein Bild. Die Endpositionen und die ±1-px-Regel sind unverändert. Die Aussage gilt für den Messstreifen, nicht für das gesamte Fenster.

```text
2026-12-31 11:52:31.866 [5216] stage: 000000000003003A's way done, 74 frames, 2 of its own, waited 12 ms, 12 ms for the screen, 0 ms for it, drawn anew after 67 ms
2026-12-31 11:52:35.667 [5216] stage: 000000000003003A's way done, 82 frames, 2 of its own, waited 12 ms, 12 ms for the screen, 0 ms for it, drawn anew after 67 ms
```

## Hänger beim Beenden von F347V102

`core: WuYou 3.4.7`. Nach `--exit` war der eigene Laborprozess nach 15 s noch aktiv. Die lokale Stapelaufnahme war erfolgreich. Beim Zeitlimit von rund 53 s wurde nur der verifizierte Laborprozess beendet. Die Serie stoppte. Installiertes WuYou 3.4.6 und Leiste wurden wieder gestartet und auf Antwort geprüft. Der erste Lauf war nach 1562 ms beendet.

Beim Schnappschuss zeigte der Hauptfaden von innen nach außen `NtUserMsgWaitForMultipleObjectsEx ← PatientCall ← TryAppBarMessage ← BarAir::Take ← BarAir::Proc`. Der Beside-Faden stand in `SleepConditionVariableSRW` über `_Cnd_wait`. Keine Meldung `core: closing: waiting` oder `core: exited` im lokalen Protokoll. Bitte prüfen, ob der Beenden-Befehl überhaupt verarbeitet wurde und wie Auftrag, Rückkehr und Fertigsignal in PatientCall zeitlich zusammenliegen. Eine einzelne Aufnahme beweist weder einen Signalverlust noch eine Blockade des Explorers. Quelle sind das lokale Laufprotokoll und die Aufnahme nach 15 s. Rohstapel bleiben lokal.

## Nachtrag zu Fenstergruppen und Andocken

[Simulationen, Schließfälle und abspielbarer Vergleich](fenstergruppen/README.md). Beim Schließen eines von drei bis sechs Fenstern kreuzten sich die Wege in 26 von 46 vollständigen Neuverteilungen und in keinem der 170 Fälle mit lokalem Nachrücken. In der Gegenprobe mit drei Fenstern verhindert ein seitlicher Vorsprung die Überschneidung bei gleicher Dauer. Im Randtest mit 688 px freier Höhe und 150 % sind zwei von zwölf Tabs nicht anklickbar. Die rechnerischen Befunde sind von der Bildschirmmessung oben getrennt.
