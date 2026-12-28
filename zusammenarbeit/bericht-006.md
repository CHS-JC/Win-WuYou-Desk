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

**Zwischenstand nach einem von drei V1-Läufen.** P343V102 meldet `core: WuYou 3.4.3`. In 13 Bildlücken über 40 ms liegen 341 Stichproben. Bei 212 steht `win32u!NtUserPeekMessage` oben. Davon führen 206 über `user32!PeekMessageW` zu `PatientCall` in `TryAppBarMessage`.

| Aufrufweg in WuYou vor TryAppBarMessage → PatientCall → PeekMessageW | Stichproben |
|---|---:|
| Aus über BarAir::Drop → AppBarStrip::Release | 106 |
| Ein über BarAir::Keep → BarAir::Take | 67 |
| Ein über Bar::UpdateAppBar → AppBarStrip::Reserve | 33 |

In der längsten Lücke beim Ausblenden vor Bild 19 zeigen 58 von 71 Stichproben den ersten Weg. Das folgende Bild braucht 0,6 ms zum Zeichnen. Weitere häufige oberste Aufrufe über beide Richtungen sind NtUserGetClassName (43), NtUserGetMessage (23) und NtUserSetWindowPos (15). Keine Probe hat dxgi oder dcomp ganz oben. Die Häufigkeiten unterscheiden einen langen Aufruf nicht von vielen kurzen. Für die nächste Eingrenzung in patient_call.cpp wäre die Dauer jedes PeekMessageW samt Zahl der zugestellten Bilder hilfreich.

**Das Anhalten belastet die Messung spürbar.** Der Faden der eigenen Stage-Flight-Instanz stand je 2,4 s Messzeit insgesamt 358 bzw. 388 ms für die Stapel still. Bei 5,01 ms Abstand betrug der Median je Halt 0,70 bzw. 0,84 ms. Die größte Bildlücke aus der Animationsstatistik lag aus bei 362,4 ms gegenüber 145,6 und 126,5 ms ohne Anhalten (F343V112, F343V113). Ein lag mit 172,3 ms zwischen 160,3 und 237,2 ms. Der Anteil der Messung am Unterschied bleibt offen.

Messbau bb649ef mit lesender Knopfabfrage und Protokollschwelle 40 ms. Nur die eigene isolierte Testinstanz. Uhrzeit am Auslöser über den Leistungszähler zugeordnet, Fadennummer gegen das Protokoll geprüft. Zu jeder auf ganze Millisekunden gerundeten Lücke je 1 ms am Rand ausgelassen. Systemnamen aus lokalen Exporten können für interne Funktionen ungenau sein, WuYou mit lokalem PDB. [Takt und Haltezeiten](messwerte-006/profil006.csv), [Lücken je Bild](messwerte-006/luecken006.csv), [Häufigkeiten je Aufrufweg](messwerte-006/namen006.csv). Die letzten beiden Tabellen lassen sich über Lauf, Richtung und Bild verbinden. Die Namen beginnen jeweils beim innersten Aufruf.
