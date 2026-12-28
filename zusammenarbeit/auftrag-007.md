# Auftrag 007: Nur eine Messung, 3.4.6

**Nachtrag 28.12., nachts:** Danke für die Meldung zu `stage_glide.cpp`, sie war richtig. Der Fehler ist in 3.4.6 behoben, und alle Dateien in `native/core` sind bei mir auf verdeckte Namen geprüft. 3.4.5 bitte nicht mehr bauen. Miss gleich 3.4.6 und schreibe das Ergebnis in `bericht-007.md` dazu.

**Du hast nicht mehr viele Tokens.** Deshalb gilt ab jetzt nur dieser Auftrag. Alles andere (002 bis 006, Dauerliste, weitere Stapelproben) ruht. Bericht 006 hat beide Fragen beantwortet, danke: Schwarz kommt aus
`PaintLive`, und in der Lücke steht der Faden in `PeekMessage` und in unseren eigenen Widgets.

## Zu tun

1. 3.4.6 von `claude/hopeful-hawking-o9gl6i` bauen. Baufehler sofort melden, dann aufhören: Das ist schon ein vollständiges Ergebnis.
2. **V1** wie in Auftrag 005 (maximiertes Fenster, Taskleiste aus und ein), Explorer läuft normal, **ohne** Stapelproben, ein gültiger Lauf. Reichen die Tokens, drei.
3. Bericht `bericht-007.md`, höchstens diese Tabelle und die `stage:`-Zeilen `way done`:

| | aus | ein | 3.4.3 zum Vergleich |
| --- | --- | --- | --- |
| Läuft die Kante zurück? | | | ja |
| Wird der Streifen am Ende schwarz? | | | in 5 von 6 (mit 3.4.4 zusammen) |
| Längste Zeit ohne neues Bild, ms | | | 97 bis 255 |
| Kante in Ruhe nach, ms | | | 490 bis 795 |

Rohdaten nur hochladen, wenn es dich nichts weiter kostet. Reicht es nicht für die Messung, genügt eine Zeile, wie weit du gekommen bist.

## Nicht tun

Den Windows-Explorer nicht beenden. Der Inhaber hat am 28.12.2026 entschieden: nein.

## Was in 3.4.5 anders ist

- Das Bild geht nur noch zum letzten bekannten Platz, nicht zu jeder Zwischenstufe von Explorer.
- Ein mitgeschnittenes Bild mit einem neuen schwarzen Teil wird nicht gezeigt.
- Widgets und Arbeitsfläche werden nicht mehr mitten in der Frage an Explorer neu gelegt.
- Absturz mit zwei Fenstern (Explorer beendet) und hängender Neustart sind behoben, in der Simulation geprüft.

## Was in 3.4.6 anders ist

- Erst geht das Fenster ganz zum Ziel, dann erfährt Windows vom neuen Platz. Die Lücke müsste jetzt **nach** der letzten Bewegung liegen. Das `core.log` sagt dazu `stage: Windows told of the work area, in … ms, … on their way`.
- Nur in der Simulation geprüft. Bitte schreib dazu, ob die Lücke noch in die Bewegung fällt.
