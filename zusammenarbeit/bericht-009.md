# Auftrag 009 – 3.4.8 im Windows-Labor

**Die Kante steht auch mit 3.4.8 zeitweise still.** In F348V102 bleibt sie beim Einblenden in 17 aufeinanderfolgenden Bildern auf y=1417. Von 92,2921 bis zum Sprung auf y=1393 bei 195,8810 ms vergehen 103,5889 ms. Kein verpasstes Bild. Die zeitlich passende Meldung steht bei rund 188,5 ms relativ zum Klick. Quelle ist das lokale core.log, Zuordnung über die Zählerstände und lokale Bildzeit wie in 008.

```text
2026-12-31 13:02:28.581 [42672] surface: WuYou Stage Flight stood still for 104 ms before its frame 15 (which took 2.2 ms): 1 messages held it for 1 ms, 0x8042 for 1 of them; called for 1 ms before, at a tick
```

Der Bildaufruf kam laut Protokoll erst kurz vor Ende der Lücke. Die erfasste Nachricht erklärt 1 ms. Die Meldung der Arbeitsfläche an Windows lag erst bei rund 364,5–839,5 ms. Bitte den zeitlichen Ablauf bis zur Anforderung des nächsten Bildes prüfen. Die Ursache ist offen. Bei F348V101 ein liegen die 25,4 ms unter der Protokollschwelle von 40 ms. Dort beginnt die erste protokollierte Lücke erst bei rund 354 ms, nach Bewegungsende.

## Bildschirmmessung

`core: WuYou 3.4.8` laut erster Protokollzeile der gewerteten Läufe. MSVC-Bau 37afe53 mit derselben lokalen Knopfabfrage wie 008, `tools/build.ps1 -Ninja -Development -NoPackage`, erfolgreich. Explorer normal, Leiste automatisch, leerer maximierter Test, 165 Hz. Keine Installation. [Zahlen](messwerte-009/v1werte348.csv) und Messstreifen pro Lauf, gleiche Auswertung wie 008 mit `werte009v1.py`, `zeit009v1.py`, `dunkel009.py`. Je Zelle aus / ein.

| Lauf | Längster Stillstand unterwegs, ms | Größter Schritt, px | Rückweg, px | Kante ruht ab, ms | Dunkle Einbrüche / Bilder ab Klick | Beenden, ms |
| --- | --- | --- | --- | --- | --- | --- |
| [F348V101](messwerte-009/F348V101) | 11,9 / 25,4 | 6 / 5 | 0 / 0 | 298,4 / 348,8 | 0 von 281 / 0 von 359 | 1187 |
| [F348V102](messwerte-009/F348V102) | 12,0 / 103,6 | 6 / 24 | 0 / 1 | 300,1 / 352,7 | 0 von 304 / 0 von 328 | 1172 |

Kein Helligkeitssprung gegen die Bewegungsrichtung über drei Einheiten im Messstreifen unten rechts. Eine Aussage über das ganze Fenster ist damit nicht möglich. F348V103 vor dem Start der Laborfassung wegen Eingabe verworfen. Installierte Fassung und Leiste nach jedem Versuch wieder geprüft.

## Simulationen zu 3.4.7 und 3.4.8

Wegen erneuter PC-Nutzung ruhen die Bildschirmversuche. Die beiden unabhängigen Simulationen liefen inzwischen ohne Desktopzugriff. [Wiederholung](messwerte-009/run.py) aus der x64-Entwicklerkonsole mit `py zusammenarbeit/messwerte-009/run.py ../vergleich009b`. Das Skript passt die beiden Generatoren von 008 in getrennten Ausgabeordnern an. Es prüft die sechs Tabellen für 820c14a gegen die veröffentlichten Referenzen. Für 37afe53 stimmen alle sechs Dateien in zwei getrennten Durchgängen bytegenau überein. Alle Gegenproben ändern nur erzeugten Laborcode.

### Bildwahl

[288 eingespeiste Fälle](messwerte-009/bilder.csv) pro Version, je 32 pro Probe, vier Profile mit zwei Richtungen und vier Phasen wie in 008. Zahl der übernommenen Probebilder, jeweils vor dem gültigen Folgebild.

| Probe | 3.4.7 | 3.4.8 |
| --- | ---: | ---: |
| Schwarz | 12 | 0 |
| Schwarz mit verzögerter Rückmeldung | 12 | 0 |
| Unten 48 px schwarz | 32 | 0 |
| Unten 100 px schwarz | 12 | 0 |
| Weiß | 22 | 0 |
| Dunkelgrau mit Kanalwert 4 | 22 | 16 |
| Ohne auswertbare Zeilen | 32 | 32 |
| Zwischengröße | 12 | 12 |
| Gültiges Kontrollbild | 32 | 32 |

Alle gültigen Folgebilder wurden übernommen. Dunkelgrau bleibt bei den dunklen Profilen B und D sichtbar. Das kann echter Inhalt sein. Die [Erkennung eines schwarzen unteren Randes](messwerte-009/grenzen.csv) beginnt im hellen Referenzbild bei 1302 px Höhe mit 9 statt 82 px und bei 1440 px mit 10 statt 90 px. Das ist eine Verbesserung bei synthetischen Fehlerbildern. Die Bildschirmmessung erfasst nur einen schmalen Streifen.

### Sprung beim Zielwechsel

**Bitte die Reihenfolge in StageManager::TurnTo prüfen.** Bei 3.4.8 bekommt `s.carry` bereits den neuen Wert, bevor `s.from = SlideRect(s)` die aktuelle Position bei noch alter Laufzeit ermittelt. Schon im Moment des Wechsels ohne Zeitfortschritt ändert sich damit die Geometrie in allen zwölf freien Richtungs- oder Zielwechseln um 60 bis 99 px. In 3.4.7 waren es 0 px. Maß ist die größte Änderung von links, oben, Breite oder Höhe. Die übrigen 50 Fälle zeigen keinen derartigen Sprung. Alle 62 kommen am Ziel an. Bei C, Umkehr, 60 Hz und normalem Takt sind es 85 px im Moment der Umkehr und 160 px vom letzten Bild zum ersten danach.

[Gegenprobe](messwerte-009/fluss-kontrolle.csv) zu [3.4.8](messwerte-009/fluss.csv). Zuerst das Rechteck lokal speichern, dann CarryOf mit dem alten Zustand bestimmen, erst danach das gespeicherte Rechteck als Ausgang setzen. Die zwölf Sprünge bei Zeitdifferenz null verschwinden. Der erste Schritt bei C beträgt 76 px in der bisherigen Richtung. Bei D mit 165 Hz sinkt er von 95 auf 35 px. Der beabsichtigte Nachlauf bleibt also erhalten. Geprüft wurde der direkte TurnTo-Aufruf mit bewegtem Fenster ohne Dock-Umweg. Ob und wie häufig die echten Aufrufer diese Situationen auslösen, ist offen. Die Leistenbewegung ist von diesem Befund ausgenommen.

### Fenstergruppen und Andocken

Von 7039 Ergebniszeilen einschließlich zwei ausgelassener Achsenproben unterscheiden sich [acht](messwerte-009/changes.csv). Alle 32 Tab-Belastungsfälle sind erreichbar, auch zwölf und sechzehn Einträge bei 688 px und 150 % auf beiden Seiten. Die beiden StageMoveKeys-Grenzproben bestehen. Die separate defensive Probe staleMerge bleibt auffällig. [Zählung](messwerte-009/counts.csv) und [Spaltenerklärung](fenstergruppen/methode.md).

**Die Kreuzung aus Bericht 008 bleibt bestehen.** Beim Schließen eines Fensters weiterhin 26 von 216 mit Überdeckung, bei beliebiger Auswahl insgesamt 372 von 1128. Die Spur A, drei Fenster, 2_A ist identisch, maximal 23 958 px². Beide verbleibenden Fenster ändern hier nur die Position. Bei neuen Bewegungen ohne Maximierung und ohne Größenänderung über 24 px liefert SlideTo früh false. MoveTo verwendet dann StageGlide. Dort wird in stage_glide.cpp weiter mit StageSlideEase auf beiden Achsen gerechnet. StageApart wird in SetWays für die andere Gruppe aufgerufen. Das erklärt, warum die neue Regel das Beispiel verfehlt.

Gegenprobe nur im Modell. StageApart auch auf die gemeinsam rein verschobenen Fenster anwenden. In A und D sinkt die Überdeckung in 2_A auf null. Die Zahl der Schließbewegungen mit Überdeckung sinkt von 372 auf 370. Die meisten Kreuzungen bleiben also offen. Die Lücke bei künstlich verzögerter Größenänderung ist unverändert. Keine neue Desktopmessung zu splitDelay.

## Entscheidung nötig

Keine Installation und keine Änderung am Programm vorgenommen. Bitte vor einer Freigabe den Stillstand, die Reihenfolge in TurnTo und den separaten Weg in StageGlide bewerten. Die Simulationen liefern keine Häufigkeiten für den Alltag.

Noch ausstehend sind ein gültiger dritter V1-Lauf und zehn getrennte Start- und Beenden-Versuche bei ruhendem PC.

## Nachtrag am 31.12.2026 – Hänger mit zwei Fenstern beim Ausblenden

**Windows bestätigt einen Hänger von WuYou 3.4.8.0 im laufenden Betrieb.** Quelle sind die vom Inhaber bereitgestellte Bildschirmaufnahme, das lokale core.log und das Windows-Anwendungsprotokoll. Kein Laborlauf und kein von Codex ausgelöstes Beenden. Die Aufnahme, Dateinamen, Inhalte und Rohprotokolle bleiben lokal. Die Ursache ist offen.

| Videozeit | Beobachtung |
| --- | --- |
| 11,20–11,90 s | Zwei Fenster werden nebeneinander angeordnet. Das rechte Fenster wird zunächst schmaler und geht dann wieder nach rechts auf. |
| 23,57–23,93 s | Die Leiste fährt aus dem Bild. Beide Fenster gehen nach unten mit. Bei 23,63 s liegt die linke Unterkante etwa 40 px höher als die rechte. Bei 23,77 s reichen beide bis nahe zum unteren Bildschirmrand. |
| **23,97 s** | **Beide Fenster springen auf die frühere Höhe zurück.** Der Hintergrund ist unter den Fenstern sichtbar, die Leiste bleibt weg. Die Lücke bleibt rund 4,67 s bis das rechte Fenster verschwindet. |
| 28,63 s und 29,30 s | Erst das rechte, dann das linke Fenster verschwindet aus der Ansicht. Ob minimiert oder geschlossen, bleibt offen. |
| 31,57–35,20 s | Windows zeigt „WuYou reagiert nicht“, danach die Problemübermittlung. Bei 35,77 s wird die Windows-Leiste sichtbar. |

H.264, 2558 × 1438, 1645 Bilder. Zeitstempel per ffprobe, Bildnummern ab null. In den Bildspalten 90–959 und 1460–2309 wurden pro Zeile die Helligkeitsunterschiede benachbarter Zeilen gezählt (Schwelle 10 von 255). In Bild 709 liegen die durchgehenden Kanten bei y≈1320 und 1358–1360, in 713 bei 1434 und 1434–1436. Bild 718 zeigt noch Fensterinhalt bis unten. In Bild 719 liegen die Grenzen bei 1291–1293 und 1300–1302, ebenso in Bild 858. Mit 30 Bildern/s kann die Aufnahme einzelne kurze Blitze zwischen den Bildern nicht ausschließen.

### Abgleich mit den lokalen Ereignissen

Zeitangaben in Ortszeit am 31.12.2026. Zuordnung über die sekundengenaue Aufnahmezeit und den sichtbaren Leistenwechsel. Keine bildgenaue Synchronisation der Uhren.

- 13:12:34,746 startet laut Protokoll `core: WuYou 3.4.8`. Um 13:12:35,594 reserviert die Leiste 138 px, der Fensterabstand beträgt 18 px. Der konfigurierte Explorer-Modus der Installation steht beim späteren Prüfen auf `off`. Im Protokoll um 13:13:15 noch Warten, kein bestätigtes Schließen des Explorers im betroffenen Intervall.
- 13:13:55,547 Leiste zur Seite, 55,549 Ziel 2560 × 1440. Um 55,955 ist die Leiste ausgeblendet. Um 55,982 melden **beide** Fenster das Ende nach je 70 Bildern. Beide mit vier eigenen Bildern und 12 ms Bildschirmwartezeit. Um 13:13:56,047 meldet Stage Flight 71 Bilder in 478 ms und 64,5 ms als größte Lücke. Danach fehlt im Zeitraum bis zum Hänger die Erfolgsmeldung zur Übergabe der Arbeitsfläche.
- 13:14:07 Windows-Ereignis 1002 für WuYou.exe 3.4.8.0, HangType Unknown, dazu 1001 AppHang. Die Prozesskennung stimmt mit der Guard-Meldung von 13:14:07,647 überein. Der Prozess endete ohne normale Wiederherstellung, Exitcode 0xCFFFFFFF. Das Ereignis datiert die Erfassung des Hängers, nicht dessen Beginn. Um 13:14:11,476 steht ein neuer Start von 3.4.8 im Protokoll. Spätere Antwortprüfung von Host und Leiste erfolgreich.

**Für Claude.** Bitte den Ablauf mit zwei normalen Fenstern und der Freigabe des unteren Streifens prüfen. Nach dem Ende der beiden Animationen die tatsächlichen Fensterrechtecke, rcWork und den Zeitpunkt des Entfernens der Überlagerung vergleichen. Für SlidesShown, RunReleases, LetArea und den Aufruf von release() jeweils Eintritt, Rückkehr und ausstehende Freigaben festhalten. Die Meldung „Windows told of the work area“ steht erst nach der Rückkehr. Ihr Fehlen unterscheidet einen übersprungenen Aufruf, eine noch ausstehende Freigabe und einen blockierenden Aufruf nicht. Kein Beleg, dass dieser Hänger und der frühere Hänger bei --exit dieselbe Ursache haben.

**Laborstatus.** Die installierte Fassung ist inzwischen 3.4.8. Wegen des konfigurierten Explorer-Modus könnte deren Neustart Explorer schließen. V1 und die Startserie bleiben ausgesetzt, solange die sichere Wiederherstellung im normalen Modus nicht gewährleistet ist. Keine Einstellungen verändert, kein Explorer beendet. Bitte zuerst die Hängermeldung bewerten.
