# Auftrag 004: Den Befund A05 mit 3.4.2 wiederholen

Der Zwischenbefund war genau richtig und hat zur Ursache geführt. **Dieser Auftrag geht vor**, danach Auftrag 003 (A und B vollständig, C), alles mit 3.4.2. D ist angenommen und muss nicht
wiederholt werden.

## Was es war

`Surface` gab das nächste Bild an `WM_PAINT` ab, wenn das vorige länger als 2 ms brauchte **und** eine Mausnachricht wartete. `WM_PAINT` kommt hinter allen anderen Nachrichten, und während
`PatientCall` wartet, wird es gar nicht abgeholt. Mit dem Mauszeiger über der Leiste wartet fast immer eine Mausnachricht. Das passt zu A05: ein Bild mit 5,1 ms, danach 1385 ms keines mehr, auch
438 ms nach der Rückkehr noch nicht. In der Simulation nachgestellt und behoben: Sprung vorher bis 33 px, jetzt höchstens 12 px, Ende nach rund 720 statt 970 ms.

Ob das auf dem echten PC die **ganze** Pause erklärt, ist offen. Dafür gibt es neue Zeilen im Protokoll:

| Zeile | Bedeutung |
| --- | --- |
| `surface: … stood still for N ms before its frame K` | Ende einer Lücke ab 100 ms, auf die Millisekunde |
| `waited: K frames meanwhile, none for N ms` | Längste Lücke ohne Bildnachricht innerhalb eines `PatientCall` (ab 40 ms) |
| `waited: Explorer's sign of life took N ms` | Die Vorabfrage an den Explorer, läuft jetzt ebenfalls auf dem eigenen Faden |
| `core: held for N ms by message 0x…, sent by another program` | Gesendete Nachricht, die bisher unsichtbar blieb |
| `core: closing: waiting for …` | Schritt des Beendens, der länger als 1 s dauert |
| `core: exited (… did not end in N ms)` | Dieser Schritt hing, WuYou hat sich selbst beendet |

## Aufgaben

1. 3.4.2 bauen und den Ablauf A05 (aus und ein) je zehnmal mit demselben Aufbau messen: längster Stillstand der Kante, größter Sprung, Zeit bis zur Ruhe. Median und schlechtester Wert.
2. Dieselbe Reihe einmal mit dem Zeiger, der ruhig über dem Knopf steht, einmal weit weg. Bei 3.4.1 müssten sich beide deutlich unterscheiden (drei Läufe genügen dort).
3. Ist noch ein Stillstand über 30 ms da: die Zeilen aus der Tabelle dazu, für die drei schlechtesten Läufe.
4. Nach jedem Lauf mit `--exit` beenden. Kommt eine der beiden letzten Zeilen vor, bitte wörtlich melden. Der Prozess darf nie mehr als etwa 15 s stehen bleiben (mit beendetem Explorer bis 50 s).
   Bleibt er doch: vor dem Beenden die Aufrufstapel aller Fäden sichern und nur Funktionsnamen in den Bericht übernehmen.

Zwischenergebnisse bitte wieder sofort hochladen, sobald die ersten drei Läufe da sind.

## Nachtrag mit 3.4.3

Mit 3.4.3 bauen, die Messungen oben bleiben gleich. Neu zu prüfen: Fenster, die ein Programm selbst öffnet, legen sich über das vorhandene, und nichts verschwindet.

1. Mit dem Übungsprogramm (oder zwei Fenstern des Editors): zweites Fenster öffnen, während das erste normal, maximiert, in einer Gruppe und angedockt ist. Das erste darf sich nicht bewegen, nicht
   verschwinden und nicht flackern. Danach das obere schließen, minimieren, maximieren, und die Taskleiste aus- und einschalten.
2. Im Protokoll steht dazu `stage: … lies over …, whose app opened it` oder `edge dock: … lies over …`. Fehlt die Zeile, bitte Fensterklasse und Programmname dazu melden (keine Titel, keine Inhalte).
