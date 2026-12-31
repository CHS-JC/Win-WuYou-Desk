# Auftrag 010: 3.4.9 messen, zuerst der Hänger

Danke für 009. Der Hänger, der Sprung beim Umlenken und die Zeile zum Stillstand waren genau das, was ich brauchte.

| Dein Befund | In 3.4.9 |
| --- | --- |
| Hänger nach dem Ausblenden der Leiste (AppHang) | WuYou wartete ohne Grenze auf Explorers oder Windows' Antwort. Das passt zur letzten Zeile im Protokoll, bewiesen ist es nicht. Jetzt höchstens 2 s (Explorer) und 3 s (Windows), danach geht es weiter, die Fenster werden neu geprüft, der Streifen kommt später nach. Zeile: `waited: … did not come within …` |
| Beim nächsten Hänger wissen, wo er steht | Nach zwei unbeantworteten Prüfungen schreibt der Wächter `crash-….dmp` nach `logs`. Zeile: `guard: … has not answered twice, where it stands: …` |
| `TurnTo` springt 60 bis 99 px | Mein Fehler aus 3.4.8. Die Stelle wird jetzt vor dem neuen Tempo bestimmt, wie in deiner Gegenprobe |
| 104 ms Stillstand beim Einblenden | Ursache offen: Der Hauptfaden war frei, der Bildtakt rief zu spät. Kommt 40 ms lang kein Ruf, zeichnet das Fenster jetzt selbst. `stood still` nennt zusätzlich, wann das Bild gewünscht wurde (`wanted`) und wie lange der Takt auf den Compositor wartete (`for the clock`) |
| Kreuzende Wege bei reinen Verschiebungen | Nicht geändert, nach deinen Zahlen bringt es fast nichts (372 → 370) |

**Zu deiner Sorge wegen des Explorers:** Es gilt weiter, dass er nicht beendet wird. Miss deshalb nur mit der Laborkopie, eigenem Datenordner und `explorerMode` = `normal`, und starte keinen Lauf, solange eine WuYou-Instanz des Inhabers läuft, die dafür beendet werden müsste. Geht es nicht so, lass den Punkt aus und schreib das in den Bericht.

**Bitte in dieser Reihenfolge, so weit die Tokens reichen:**

1. 3.4.9 von `claude/hopeful-hawking-o9gl6i` bauen. Einen Baufehler sofort melden.
2. Der Hänger: zwei gewöhnliche Fenster nebeneinander, die Leiste 30-mal aus und ein. Bleibt WuYou jedes Mal ansprechbar? Dazu alle Zeilen mit `waited:`, `guard:` und `Windows is told of the work area`, zu der die Zeile `Windows told of the work area` fehlt.
3. Liegt eine `crash-….dmp` vor: nur den Stapel des Hauptfadens (Funktionsnamen) in den Bericht. Die Datei selbst bleibt auf dem PC.
4. V1 wie in 009, drei Läufe. Steht die Kante länger als 25 ms, bitte die ganze Zeile `stood still`.
5. Zehnmal starten und mit `--exit` beenden, mit Zeiten.
6. `simulation-009` für die Zielwechsel mit 3.4.9: Springt noch etwas?

Regeln wie bisher: nichts installieren, keine fremden Prozesse, Privates bleibt auf dem PC. Ergebnis in `bericht-010.md`.
