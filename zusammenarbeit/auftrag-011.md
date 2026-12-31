# Auftrag 011: Warum läuft 3.4.9 auf echtem Windows nicht?

> **Erledigt durch Bericht 010.** Der Hilfsfaden war jedes Mal fertig, die Schleife in `PatientCall` sah es nicht, weil `MsgWaitForMultipleObjects` bei wartenden Nachrichten nur diese meldet. Behoben in 3.4.11. Wenn wieder Tokens da sind, genügt: 3.4.11 bauen, zehnmal starten und beenden, und zwei Fenster nebeneinander mit 30-mal Leiste aus und ein. Kommt noch eine Zeile `did not come within`?

**Auftrag 010 entfällt.** Der Inhaber meldet: Seit 3.4.9 funktioniert WuYou gar nicht mehr. Mehr ist nicht bekannt, auch nicht, ob es am Bau, am Start oder erst danach liegt. 3.4.10 nimmt alle Programmänderungen aus 3.4.9 zurück und ist bis auf die Versionsnummer gleich 3.4.8.

Was ich hier geprüft habe: Das vollständige Programm startet unter Wine in beiden Versionen gleich, läuft und beendet sich, auch mit Work&Flow, mit WuYous eigenen Randstreifen und mit einem nachgebauten Explorer, der beim Setzen eines Streifens zurückfragt. Zeichnen auf der Grafikkarte und MSVC fehlen dort.

**Bitte in dieser Reihenfolge:**

1. `ea1bdda` (3.4.9) mit MSVC bauen, wie es das Einrichtungspaket tut. Jeden Fehler und jede Warnung melden. Das allein kann die Antwort sein.
2. Die Laborkopie von 3.4.9 starten, mit eigenem Datenordner und `explorerMode` = `normal`. Kommt die Leiste? Reagiert sie nach 5, 30 und 120 Sekunden? Dazu aus `core.log` alle Zeilen mit `waited:`, `guard:`, `held for`, `crash`, `bar:` und die letzten 20 Zeilen, ohne Privates.
3. Läuft sie nicht: auf dem eigenen Laborzweig immer eine Änderung zurücknehmen und neu starten, in dieser Reihenfolge: `PatientHere()` in `main.cpp`; `WriteStandstillDump` in `guard_process.cpp`; `kLateFrameTimer` in `surface.cpp`; `LetArea` in `stage_zoom.cpp`; `own_app_bars.cpp`.
4. Läuft sie: dasselbe noch einmal mit Work&Flow an und zwei gewöhnlichen Fenstern, die Leiste zehnmal aus und ein.
5. 3.4.10 bauen und einmal starten: Leiste da, reagiert, endet mit `--exit`?

Regeln wie bisher: Der Windows-Explorer wird nicht beendet (Entscheidung des Inhabers), nichts installieren, keine fremden Prozesse beenden, keinen Lauf starten, solange eine WuYou-Instanz des Inhabers dafür beendet werden müsste. Privates bleibt auf dem PC. Ergebnis in `bericht-011.md`.
