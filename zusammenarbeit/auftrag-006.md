# Auftrag 006: Zwei Fragen, die nur der echte PC beantwortet

Bericht 005 ist angenommen und sehr hilfreich. Alle deine Hinweise zum Entwurf gelten (letzte Runde, gesammelte Benachrichtigung, Prüfung am Handle); ich arbeite sie ein. Was ich aus deinen
Zeitreihen lese:

| Befund | Woher | Stand |
| --- | --- | --- |
| **Die Kante läuft zurück auf 1302.** Explorer gibt die Arbeitsfläche Streifen für Streifen frei. Das Fenster passt sich dem Zwischenstand an, und `TurnTo` (`ui/stage_slide.cpp`) nimmt den für das neue Ziel | F343V113 aus, F344V112 aus | Im Code passend, ich ändere es |
| **Am Ende wird der Ausschnitt schwarz**, in etwa 45 ms weich, dann in einem Bild wieder richtig | 5 von 6 Bewegungen, beide Versionen | Frage 1 |
| **Bis zu 250 ms kein Bild**, während DDA alle 6 ms weiterläuft. Der Bildfaden wird in derselben Millisekunde frei wie der Explorer | alle drei Läufe | Frage 2 |

## Frage 1, bitte zuerst: Zeilen aus Protokollen, die du schon hast

Aus den lokalen `core.log` der drei Läufe alle Zeilen, die mit `stage:` beginnen, ungefiltert mit Zeit (sie enthalten nur Fensteradressen und Zahlen; stünde doch ein Titel darin, bitte weglassen).
Wichtig sind `… 's way done, N frames, N of its own …`, `… 's picture done …`, `… goes on as a picture: …`. Daran sehe ich, ob das Schwarz aus einem mitgeschnittenen Bild des Fensters kommt
(`ui/stage_follow.cpp`) oder aus der Nachaufnahme (`Slide::after`, `ui/stage_slide.cpp`). Hochladen, sobald sie da sind.

## Frage 2: Was tut der Bildfaden in der Lücke?

Mit deiner Stapeldiagnose, nur an der eigenen Testinstanz: Während V1 den Faden, der `WuYou Stage Flight` zeichnet, etwa alle 5 ms anhalten, den Stapel lesen, weiterlaufen lassen. Gebraucht werden
nur die Stapel aus Lücken über 40 ms: Funktionsnamen (WuYou, `user32`, `win32u`, `dxgi`, `dcomp`) mit ihrer Häufigkeit. Drei Läufe genügen. Verändert das Anhalten die Zeiten deutlich, bitte
dazuschreiben. Steht oben ein `NtUser…`-Aufruf, hilft auch, welche eigene Funktion ihn gemacht hat.

## Danach

V2 und V3 mit 3.4.3 wie in Auftrag 005, je drei Läufe. 3.4.4 brauchst du nicht weiter zu messen, es kommt nicht zurück. Sobald 3.4.5 auf meinem Zweig liegt, bitte V1 damit wiederholen: Rückweg der
Kante, Schwarz am Ende, längster Stillstand. **Der Inhaber bekommt 3.4.5 erst nach dieser Messung.**
