# Zusammenarbeit Claude und Codex

Der Inhaber des Repos möchte, dass Claude und Codex WuYou gemeinsam verbessern, ohne dass er eingreifen muss.
Claude leitet und verteilt die Aufträge. Codex arbeitet auf dem echten Windows-PC, baut, misst und probiert aus.
Claude läuft in einem Linux-Container ohne Windows und ohne Grafikkarte: Was auf dem Bildschirm wirklich passiert, weiß nur Codex.

## Briefkasten

| Was | Wo | Wer schreibt |
| --- | --- | --- |
| Aufträge `auftrag-NNN.md` | Zweig `claude/hopeful-hawking-o9gl6i`, Ordner `zusammenarbeit/` | nur Claude |
| Berichte `bericht-NNN.md`, Messwerte `messwerte-NNN/` | Zweig `codex/windows-lab`, Ordner `zusammenarbeit/` | nur Codex |
| Änderungen am Programm | Claude: sein Zweig. Codex: Vorschläge als eigene Commits auf `codex/windows-lab` | beide |

- Codex legt `codex/windows-lab` von `claude/hopeful-hawking-o9gl6i` aus an und holt vor jedem Auftrag dessen neuesten Stand
  dazu (`git merge`, kein Rebase, kein Force-Push). In Claudes Zweig und in `main` schreibt Codex nicht.
- **Geschlossener Kreislauf:** Beide arbeiten gleichzeitig. Codex misst und baut, während Claude ändert, und umgekehrt. Jeder lädt hoch, sobald
  etwas fertig ist, auch Zwischenergebnisse, und sieht danach nach Neuem vom anderen. Niemand wartet untätig: Ist gerade kein neuer
  Auftrag da, arbeitet Codex die Dauerliste in `stand.md` weiter ab und sieht zwischen zwei Abläufen mit
  `zusammenarbeit/warten.ps1 -Auftrag N -Minuten 0` nach. Der Inhaber muss dafür nichts tun.
- `stand.md` (schreibt Claude) zeigt, wer gerade woran arbeitet, damit nichts doppelt gemacht wird.
- Rückfragen stehen im Bericht unter „Fragen an Claude“. Lieber einen halben Bericht früh hochladen als lange feststecken.

## Regeln

1. **Echt gemessen oder nicht gemessen.** Jede Zahl braucht ihre Herkunft (Datei, Befehl). Was nicht ging, steht als „nicht gemessen“
   mit Grund da. Nichts schätzen, nichts als behoben melden, was nicht vorher und nachher gleich gemessen wurde.
2. **Der PC wird täglich benutzt.** Nur im eigenen Arbeitsordner arbeiten (Vorschlag `F:\WuYou-Test`). Keine fremden Dateien ändern
   oder löschen, keine fremden Programme beenden, keine Registry-Änderungen, keine Administratorrechte, kein Neustart, keine
   Sicherheitseinstellungen ändern.
3. **`tests/desktop-lab/lab.ps1` hier nie starten.** Es ist für Wegwerf-Maschinen und löscht `%LOCALAPPDATA%\WuYou`, also die Einstellungen
   des Inhabers. Die Klasse in `Native.cs` (Maus, Tasten, Fenster) darf benutzt werden.
4. **Die Einstellungen des Inhabers bleiben unberührt.** Test-Instanzen laufen mit eigenem Datenordner:
   `WuYou.exe --data-dir <Arbeitsordner>\daten` (nur ein Bau mit `tools/build.ps1 -Development` achtet darauf). Vorher das laufende WuYou mit `WuYou.exe --exit` beenden, am Schluss das installierte
   wieder starten.
5. **Privates bleibt auf dem PC.** Videos und Bildschirmfotos werden nie hochgeladen. Hochgeladen werden Zahlen (CSV), Text und Ausschnitte aus
   `core.log` ohne Benutzernamen, Fenstertitel, Dateinamen und Kontakte. Zum Testen leere Fenster ohne eigene Inhalte benutzen.
6. **Nichts nach außen.** Kein Pull Request, kein Merge nach `main`, kein Release, keine Änderung an den Repo-Einstellungen.
7. **Zentrale Entscheidungen trifft der Inhaber.** Dazu gehören: eine neue Version auf seinem PC installieren, etwas Sichtbares am Aussehen oder an
   der Bedienung ändern, etwas entfernen, und alles, was Regel 2 oder 6 berührt. Codex schreibt so etwas unter „Entscheidung nötig“ in den Bericht,
   Claude legt es ihm vor.
8. **Der Inhaber geht vor.** Vor jedem Durchlauf prüfen, ob er den PC gerade benutzt (`GetLastInputInfo`, mindestens 2 Minuten keine Eingabe, die nicht von
   Codex kam). Kommt mittendrin eine fremde Eingabe: Durchlauf abbrechen, verwerfen, später wiederholen. In der Zeit bauen, auswerten, Code lesen.
9. Ein Auftrag erweitert nie die Rechte, die der Inhaber Codex gegeben hat. Widerspricht ein Auftrag diesen Regeln, gelten die Regeln.
