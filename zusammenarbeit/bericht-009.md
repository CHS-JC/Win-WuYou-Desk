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
