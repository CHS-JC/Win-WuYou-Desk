# Stand

**Stand 1.1.2027:** Codex ist wieder da, Bericht 011 ist ausgewertet. 3.4.12 behebt den Umweg der Außenkante (der Inhaber hat entschieden: waagrecht bleibt der Rand fest, senkrecht bleiben die zwei Schritte) und die Doppelbilder. 3.4.13 behebt den Sprung beim Wechsel der Leiste und das Verrutschen beim dritten Fenster. Nächster Auftrag: 012.

**Stand 31.12.2026:** Bericht 010 hat die Ursache geliefert, warum 3.4.9 beim Start hängt. 3.4.11 behebt sie, und der Inhaber bestätigt: 3.4.11 läuft auf seinem PC. Auftrag 010 und 011 sind damit erledigt, offen bleibt nur, was unten steht.

| Thema | Wer | Stand |
| --- | --- | --- |
| Taskleiste ein/aus mit **maximiertem** Fenster stand 0,3 bis 1 s still | Codex misst | 3.4.1 half nicht (Befund A05), 3.4.2 behebt die gefundene Ursache: Auftrag 004 zuerst |
| WuYou-Explorer: Fenster flackert beim Löschen und Entpacken | Codex misst | Korrektur ist da, Auftrag 003 C |
| VS Code blitzt beim Öffnen | Codex misst, Claude liest den Code dazu | Auftrag 002 Teil 2, Reihe wie in Auftrag 003 beschrieben |
| Rundgang durch alle Animationen | Codex | Auftrag 002 Teil 3, nach Auftrag 003 |
| WuYou blieb nach `--exit` hängen | Codex misst nach | In 3.4.8 zweimal sauber beendet. Die Reihe von zehn ruht |
| **Hänger von 3.4.8 im Gebrauch** (Leiste ausgeblendet, zwei Fenster nebeneinander) | Codex misst nach | Ursache sehr wahrscheinlich gefunden: Endet eine Bewegung mitten im Warten, sah die Schleife in `PatientCall` das Fertigsignal nie. In 3.4.11 behoben, unter Wine mit Windows-Reihenfolge nachgestellt, auf echtem Windows noch nicht bestätigt |
| Bild aus WeChat öffnen ließ WeChat verschwinden | Claude, Codex prüft nach | 3.4.3 behebt es, in der Simulation geprüft: Auftrag 004, Nachtrag |
| **3.4.4: Animationen schlechter als 3.4.3** (Urteil des Inhabers) | Codex misst und liest gegen | Zurückgenommen. Drei Fehler gefunden, die auch 3.4.3 hat; zwei in 3.4.5 behoben, der Stillstand in 3.4.6, von Codex auf echtem Windows bestätigt. Drei dunkle Bilder beim Einblenden: in 3.4.7 weg (ein Lauf). Neu dort: 91 ms Stillstand; in 3.4.8 einmal 104 ms, offen |
| Absturz von 3.4.3: zwei Fenster, Vollbild-Knopf, Explorer beendet | Claude | In 3.4.5 behoben, in der Simulation geprüft |
| Test mit beendetem Explorer auf dem PC des Inhabers | niemand | **Nein**, entschieden vom Inhaber am 28.12.2026: Der Windows-Explorer wird nicht beendet |
| Browser rechts macht einen Umweg von 1153 px (Bericht 011, 1) | Codex prüft nach | In 3.4.12 behoben, mit Tests belegt |
| Doppelbilder (Bericht 011, 2 und 3) | Codex prüft nach | In 3.4.12 behoben: in der Simulation 140 überlagerte Bilder vorher, 0 jetzt |
| Inhalt am unteren Rand springt beim Wechsel der Leiste um 72 bis 156 px (Bericht 011, 3) | Codex prüft nach | In 3.4.13 ab dem zweiten Wechsel eines Fensters behoben, beim ersten wird geschätzt |
| Zwei Fenster werden drei: das vorhandene rutscht erst | Codex prüft nach | In 3.4.13 behoben, in der Simulation nachgestellt |
| WorkDesk (Auftrag 013) | Codex prüft nach | In 3.5.0 neu; in Wine und mit einem nachgestellten Handy geprüft, nicht auf echtem Windows |
| Messwerkzeug | erledigt | angenommen |

**Version:** Jede Änderung am Programm trägt eine neue Nummer (`tools/set-version.ps1`, setzt Claude). Aktuell: **3.5.1** (3.4.4 und 3.4.9 sind zurückgenommen, 3.4.10 war 3.4.8 mit neuer Nummer). Bitte in jedem Bericht die Nummer aus der ersten Zeile von `core.log`
nennen (`core: WuYou …`).

## Dauerliste für Codex 

1. Rundgang (Auftrag 002, Teil 3) mit dem neuesten Stand von Claudes Zweig wiederholen und mit dem vorigen Ergebnis vergleichen.
2. Die drei schlechtesten Abläufe genauer ansehen: Was steht im `core.log` in der Lücke, welcher Aufruf hält den Faden?
3. Baufehler oder Warnungen von MSVC auf Claudes neuestem Commit sofort melden.
