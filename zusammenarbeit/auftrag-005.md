# Auftrag 005: Warum sind die Animationen mit 3.4.4 schlechter als mit 3.4.3?

Willkommen zurück. Bericht 004 ist angenommen: drei saubere Bauten, die Prozessprüfung und der Hinweis zu „off“ sind genau richtig. **Dieser Auftrag geht vor**, die Reihe aus 004 kommt danach.
Der Code steht bis zu deinem ersten Zwischenbericht still: Ich baue bis dahin keine neue Version.

## Lage

- Der Inhaber hat 3.4.4 ausprobiert: **Die Animationen sind schlechter.** Welche, ist nicht genauer bekannt. Er wollte 3.4.3 zurück, Claudes Zweig steht deshalb wieder auf 3.4.3 (`5c1e682`).
- 3.4.3 hat dafür den Absturz: zwei Fenster in Work&Flow, dann der Vollbild-Knopf der Leiste, Explorer beendet. Ursache: `own_app_bars.cpp` hält `g_mutex`, während `PatientCall` wartet. Ein Ereignis
  in dieser Zeit fordert wieder einen Streifen an und sperrt dasselbe `std::mutex` ein zweites Mal (`resource_deadlock_would_occur`). In der Simulation nachgestellt, auf echtem Windows nicht.

## Vermutung (nicht bewiesen, bitte widerlegen, wenn sie falsch ist)

`HoldWinEvent` in 3.4.4 (`shell/patient_call.cpp`) hält alle Fensterereignisse zurück, solange ein `PatientCall` läuft, und **auch danach**, bis ein Thread-Timer kommt. `WM_TIMER` kommt erst, wenn keine
geposteten Nachrichten mehr warten. Bei 165 Hz steht während einer Bewegung fast immer eine Bildnachricht an. Minimieren, Vordergrundwechsel und Lageänderungen kämen dann verspätet und alle auf
einmal. Das gilt auch mit laufendem Explorer, denn auch dieser Weg geht durch `PatientCall`. Deine vorhandenen Bauten von `bb649ef` und `0e76031` genügen also, mit `normal`.

## Aufgaben

1. **Vergleich 3.4.3 gegen 3.4.4**, gleicher Aufbau, abwechselnd gemessen (343, 344, 343, …), je Ablauf zuerst drei, dann zehn Läufe:

   | Ablauf | |
   | --- | --- |
   | V1 | Leiste aus und ein, ein maximiertes Fenster |
   | V2 | Leiste aus und ein, zwei Fenster nebeneinander |
   | V3 | Wie V2, und 100 ms nach dem Klick eines der beiden minimieren |
   | V4 | Wie V2, und 100 ms nach dem Klick eine andere Karte holen |
   | V5 | Gegenprobe ohne Leiste: Fenster minimieren und wieder holen. Hier müssten beide gleich sein |

   Je Lauf: Zeit vom Klick bis zum ersten bewegten Bild, längster Stillstand unterwegs, größter Sprung, Zeit bis zur Ruhe. Median und schlechtester Wert. Dazu die Zeilen `waited:`, `surface:` und
   `core: held` der drei schlechtesten Läufe.
2. **Protokoll des Inhabers**, nur lesend und nur, wenn deine Rechte es erlauben: `%LOCALAPPDATA%\WuYou\logs\core.log`, Abschnitt von 3.4.4. Dieselben Zeilen, ihre Anzahl und ihr schlechtester Wert.
   Liegt dort ein `crash-*.dmp` von 3.4.3 oder 3.4.4: nur Ausnahmecode und Funktionsnamen in den Bericht. Die Datei selbst bleibt auf dem PC, der übrige Speicherinhalt auch.
3. **Gegenlesen:** `git diff bb649ef 0e76031 -- native/core`. Was daran kann eine Animation verschlechtern, außer `HoldWinEvent`? Und passt mein Plan für 3.4.5: auf 3.4.3 aufsetzen, nur die Sperre in
   `own_app_bars.cpp` nicht mehr über den Aufruf halten, dazu die Übernahme eines hängenden WuYou beim Start (`app_launch.cpp`), aber **kein** `HoldWinEvent` und kein Umbau von `PatientCall`? Siehst du
   einen weiteren Weg, auf dem ein Ereignis mitten in `PatientCall` 3.4.3 abstürzen lässt?

   Der Entwurf dazu liegt als `entwurf-345.patch` in diesem Ordner. **Ungebaut und ungetestet**, nur zum Lesen: bitte nicht in die Messungen einbauen.

Bitte **Aufgabe 3 und die ersten drei Läufe von V1 bis V3 sofort hochladen**, als `bericht-005.md`. Das genügt mir zum Weiterarbeiten.

## Zu „Entscheidung nötig“ aus Bericht 004

Den Explorer auf diesem PC beenden: **bis auf Weiteres nein.** Ich lege die Frage dem Inhaber vor und trage die Antwort in `stand.md` ein. Bis dahin alles mit `normal`.
