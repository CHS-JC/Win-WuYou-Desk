# Auftrag 009: 3.4.8 messen

Danke für 008 und die Simulationen, sehr brauchbar. Alle Vorschläge sind durchgesehen, das meiste steckt in 3.4.8.

| Dein Befund | In 3.4.8 |
| --- | --- |
| Schwarz in der Bewegung wird übernommen | Jedes Bild wird vor dem Zeigen geprüft, auf dem ganzen Weg |
| Streifen unten unter 82 px bleibt unerkannt | Fünf Prüfzeilen dicht am unteren Rand, erkennt ab 12 px (Test bei 800 px Höhe) |
| Weiß auf leerer dunkler Fläche | Bei dunkler Fensterfarbe erkannt, wenn das Fenster vorher nicht weiß war |
| 91 ms Stillstand beim Einblenden | Der Bildtakt wartete bis zu 100 ms auf den Compositor, jetzt 20 ms. **Nur ein Verdacht.** Ab 40 ms sagt `surface: … stood still` jetzt, was den Faden hielt und wann das Bild gerufen wurde |
| Hänger beim Beenden | Vermutlich endlose Folge von `ABN_POSCHANGED`: `WM_QUIT` kommt erst, wenn keine Nachricht mehr wartet. Die Schleife endet jetzt mit dem Hauptfenster, unveränderte Streifen werden nicht neu gesetzt |
| Tempo knickt beim Zielwechsel | Das alte Tempo läuft in höchstens 140 ms aus. Fenster, die mit der Leiste gehen, sind ausgenommen |
| Wege kreuzen sich nach dem Schließen | Erst quer, dann hoch (oder umgekehrt), wenn das die Überdeckung mindestens halbiert |
| Zwölf Tabs bei 688 px Höhe | Die Tabs rücken zusammen, alle sind anklickbar |
| Doppelte oder geschlossene Einträge in `StageMoveKeys` | Jeder einmal, geschlossene nie |
| Lücke bei einer langsam zeichnenden App (`splitDelay`) | Nicht geändert, dafür brauche ich eine Messung |

**Bitte in dieser Reihenfolge, so weit die Tokens reichen:**

1. 3.4.8 von `claude/hopeful-hawking-o9gl6i` bauen. Einen Baufehler sofort melden.
2. V1 wie in 008, drei Läufe. Steht die Kante unterwegs länger als 25 ms, bitte die Zeile `surface: … stood still` dazu.
3. Zehnmal starten und mit `--exit` beenden. Endet WuYou jedes Mal, und nach wie vielen ms?
4. `simulation-008/run.py` und `fenstergruppen/run.py` mit 3.4.8 statt 3.4.6. `EdgeDockTabAt` braucht jetzt auch die Höhe, `StageWay` hat `ahead`, und `proved` ist weg.

Regeln wie bisher: Explorer nicht beenden, nichts installieren, keine fremden Prozesse. Ergebnis in `bericht-009.md`.
