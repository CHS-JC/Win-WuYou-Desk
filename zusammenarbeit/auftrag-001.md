# Auftrag 001: Die zwei Fehler auf dem echten PC sichtbar machen und messen

Stand: 28.12.2026. Zuerst `README.md` in diesem Ordner lesen.

## Worum es geht

Der Inhaber meldet nach dem Commit `efac4a1`:

- **A:** VS Code blitzt immer noch ganz kurz, wenn man das Fenster öffnet (aus der Work&Flow-Leiste holt).
- **B:** Der Übergang, wenn die Taskleiste mit ihrem Knopf aus- und eingeblendet wird und die Fenster mitgehen, ist „extrem unflüssig“.

Bildschirm: 3840 × 2160, 240 Hz, 225 %, RTX 4070 SUPER, Windows 11 Insider (Build 26300). Claudes Simulator zeigt beide Fehler **nicht**. Deshalb ist das Ziel
dieses Auftrags nicht eine Korrektur, sondern die Ursache mit Beleg.

## Schritt 1: Welche Version läuft?

Datum und SHA-256 der installierten `WuYou.exe` notieren (Pfad des laufenden Prozesses). Im `core.log` (`%LOCALAPPDATA%\WuYou\logs`) nach diesen Zeilen
suchen. Es gibt sie erst seit `111b6f3`:

- `covered for its minimize…, as it is seen` oder `…, its picture N ms old`
- `Windows told of the work area, in N ms, M on their way`

Fehlen beide, läuft beim Inhaber noch die alte Version. Das wäre schon ein wichtiges Ergebnis: sofort als Zwischenbericht hochladen.
Aus dem vorhandenen `core.log` außerdem alle Zeilen `surface: … animated`, `live:`, `stage: … way done`, `stage: … goes on as a picture` und
`Windows told of the work area` übernehmen (ohne Fenstertitel).

## Schritt 2: Bauen

Eigener Klon im Arbeitsordner, dann `.\tools\build.ps1 -Ninja` (die Entwicklerprogramme hat die Einrichtung schon installiert, CMake und Ninja
liegen eventuell nur im Ordner der Einrichtung). Der Bau läuft mit `/W4 /WX`. Baufehler gleich melden, kleine selbst beheben und als Commit hochladen.
Gestartet wird die Test-Instanz mit eigenem Datenordner; `settings.json` dafür aus der des Inhabers **kopieren**, damit sie sich gleich verhält.

## Schritt 3: Testfenster ohne Privates

VS Code mit leerem Profil: `code --user-data-dir <Arbeitsordner>\vscode --disable-extensions --new-window <leerer Ordner>`. Dazu ein Chrome-Fenster mit eigenem
leerem Profil und als Vergleich der Editor (Notepad). Ein einfarbiger Hintergrund hinter den Fenstern macht jedes Blitzen eindeutig.

## Schritt 4: Aufnehmen, in voller Bildrate

240 Bilder pro Sekunde, sonst ist ein Blitz von einem Bild (4 ms) nicht zu sehen, zum Beispiel mit ffmpeg:

```powershell
ffmpeg -f lavfi -i "ddagrab=output_idx=0:framerate=240:draw_mouse=0" -c:v hevc_nvenc -preset p1 -tune ll -rc constqp -qp 18 -t 12 a.mkv
```

Vorher prüfen, dass die Aufnahme selbst die Bewegung nicht stört: dieselbe Bewegung mit und ohne Aufnahme, dann die Zeile `surface: … animated`
(Bilder, größte Lücke) im `core.log` vergleichen. Zusätzlich, falls ohne Administratorrechte möglich, PresentMon für WuYou und dwm.

| Fall | Ablauf | Wie oft |
| --- | --- | --- |
| A1 | VS Code aus der Leiste holen, 1,5 s warten, minimieren, 1,5 s warten | 15 |
| A2 | dasselbe mit VS Code maximiert | 10 |
| A3 | A1 mit Chrome, A1 mit Notepad (Vergleich) | je 10 |
| B1 | ein Fenster auf der Bühne; Knopf der Taskleiste: aus, 1,5 s, ein, 1,5 s | 15 |
| B2 | B1 mit zwei Fenstern nebeneinander | 10 |
| B3 | B1 mit einem maximierten Fenster | 10 |
| B4 | B1, der Zeiger kommt erst 30 ms vor dem Klick auf den Knopf | 10 |

## Schritt 5: Auswerten, Bild für Bild

**A, Blitzen:** Im Rechteck des Fensters je Bild die mittlere Farbe und den mittleren Unterschied zum vorigen Bild berechnen, dazu getrennt für Titelzeile, Seitenleiste
und Inhalt. Ein Blitz ist ein Bild oder eine kurze Folge, die sich von **davor und danach** deutlich unterscheidet. Für jeden Blitz:
Zeitpunkt ab Klick, Dauer in Bildern, Ort im Fenster, was zu sehen ist (weiß, schwarz, Hintergrund scheint durch, anderer Inhalt, andere Titelfarbe, Schatten,
Versatz um einige Pixel), und die Zeilen aus dem `core.log` ±300 ms. Bitte die Blitze auch selbst ansehen und in Worten beschreiben.

**B, Flüssigkeit:** Je Bild die Höhe der unteren Fensterkante und der Oberkante der Taskleiste bestimmen, als CSV `zeit_ms, fenster_unten, leiste_oben`. Daraus:
Zeit vom Klick bis zur ersten Bewegung (Fenster, Leiste), Dauer, Zahl verschiedener Positionen pro Sekunde, größter Stillstand mitten in der
Bewegung in ms, größter Sprung in px, größter Abstand zwischen Fenster und Leiste gegenüber der Ruhelage. Dazu, wann der neue Inhalt erscheint und ob vorher eine leere,
gestreckte oder abgeschnittene Fläche zu sehen ist.

## Schritt 6: Eingrenzen

Dieselben Messungen A1 und B1, je 8-mal, nur im Test-Datenordner geändert:

1. `"stageLive": false`
2. `"performance": "sparing"` und `"performance": "effects"`
3. Work&Flow ganz aus, reines Windows-Minimieren und -Wiederherstellen von VS Code: Blitzt VS Code auch ohne WuYou?
4. Ein zweiter Bildschirm oder HDR, falls vorhanden: nur notieren, ob aktiv.

## Schritt 7: Ursache

Die Stellen im Code, zum Start: Öffnen `ui/stage_windows.cpp`, `ui/stage_paint.cpp` (`AdvanceFlight`, `DrawFlight`, Übergabe vom Bild ans Fenster),
`ui/stage_seen.cpp`; Taskleiste `ui/stage_zoom.cpp` (`RefitAhead`, `LetArea`), `ui/stage_slide.cpp`, `ui/stage_follow.cpp`, `ui/live_window.cpp`,
`bar_stacking.cpp`. Zusätzliche Messpunkte (`Log(…)`) sind ausdrücklich erwünscht. Vermutungen durch eine kleine Änderung am Code
und dieselbe Messung prüfen. Was hilft, als eigener kleiner Commit auf `codex/windows-lab`, mit den Zahlen vorher und nachher in der Commit-Nachricht.
Große Umbauten nicht anfangen, sondern vorschlagen.

## Bericht

`zusammenarbeit/bericht-001.md` auf `codex/windows-lab`, höchstens zwei Seiten, dazu die CSV-Dateien in `messwerte-001/` (zusammen unter 5 MB):

1. Welche Version lief beim Inhaber, was wurde gemessen (Commit, Einstellungen, wie oft)
2. A: Ergebnis je Fall, Beschreibung des Blitzes, Ursache mit Beleg oder die wahrscheinlichste mit Grund
3. B: Tabelle mit den Kennzahlen je Fall, Ursache mit Beleg
4. Ausprobierte Änderungen, vorher und nachher
5. Nicht gemessen, und warum
6. Fragen an Claude
7. Entscheidung nötig (für den Inhaber)

Nach Schritt 1 und nach den ersten Aufnahmen bitte schon einen Zwischenstand hochladen. Danach: `.\zusammenarbeit\warten.ps1 -Auftrag 2`.
