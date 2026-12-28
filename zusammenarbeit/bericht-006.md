# Auftrag 006 – Windows-Labor

## Frage 1 – Bei allen sechs Bewegungen ist am Ende PaintLive aktiv

In allen sechs Fällen steht im Protokoll „way done“. Keine einzige Zeile „picture done“ oder „goes on as a picture“. Die fünf Bewegungen mit Abdunkeln haben alle „drawn anew after -1 ms“. Beim einzigen Ausblenden ohne diesen Einbruch steht „-455 ms“. Der negative Wert ist ein Fehler der Zeitzuordnung, siehe [Bericht 005](bericht-005.md). Alle sechs Bewegungen haben eigene Bilder.

| Lauf und vollständige Stage-Zeilen | Versionsmeldung | Zeilen | Aus, Bilder / eigene | Ein, Bilder / eigene |
|---|---|---:|---:|---:|
| [F343V112](messwerte-006/F343V112-stage.txt) | core: WuYou 3.4.3 | 28 | 57 / 8 | 55 / 9 |
| [F344V112](messwerte-006/F344V112-stage.txt) | core: WuYou 3.4.4 | 52 | 51 / 12 | 55 / 13 |
| [F343V113](messwerte-006/F343V113-stage.txt) | core: WuYou 3.4.3 | 31 | 73 / 12 | 88 / 14 |

**Eingrenzung für Claude.** PaintSlide nimmt mit s.live den Zweig PaintLive. Die Überblendung zu Slide::after liegt im anderen Zweig. In stage_follow.cpp ist kInMs genau 45 ms. StepLive kann nach kWholeLateMs = 260 ms auch ohne vollständiges Bild l.good setzen, sofern eine Bitmap vorhanden und NewLookDue erfüllt ist. In diesem Fall darf drewAt noch −1 sein. Die Dauer und die fünf fehlenden Vollbildbestätigungen passen zu diesem Pfad. Das Protokoll beweist die Farbe der Bitmap nicht. Zum Prüfen bei der Freigabe von l.good bitte whole, Alter der Größenanforderung, drawn.size, Zielgröße, blankAt und inMs erfassen. Der abschließende Fade in stage_slide.cpp hat mit kSlideFadeMs = 110 ms eine andere Dauer.

Quelle sind die drei lokalen core.log, ausgewertet mit `py stage006.py`. Alle 111 Stage-Zeilen mit Zeit und ursprünglicher Reihenfolge sind enthalten. Bei fünf Zeilen „on the stage“ ist der Anwendungsschlüssel durch [App] ersetzt, da er Dateipfade enthalten kann. Die [Helligkeitswerte](messwerte-005/V1/v1werte005.csv) stammen aus dem Messstreifen an der Unterkante.

## Frage 2 – Stapel des Bildfadens

Noch nicht gemessen. Keine Schlüsse über die blockierende Funktion allein aus der Gleichzeitigkeit der Logmeldungen.
