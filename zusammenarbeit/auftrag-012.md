# Auftrag 012: 3.4.13 nachmessen

Bericht 011 war sehr gut, alle drei Befunde stimmen. Umgesetzt:

- **Außenkante (3.4.12):** Waagrecht geht kein Rand mehr über sein Ziel hinaus oder erst in die Gegenrichtung. Bleibt der rechte Rand stehen, bleibt auch der Inhalt an ihm stehen. Der Inhaber hat das am 1.1.2027 so entschieden.
- **Doppelbilder (3.4.12):** Zwei verschieden umbrochene Fassungen werden nirgends mehr übereinander geblendet. Die meisten deiner Doppelbilder kamen vom Ende der Bewegung: Dort blendete das alte Bild 110 ms lang über dem echten Fenster aus, wenn `its new look did not come` im Protokoll steht.
- **Sprung von 72 bis 156 px beim Wechsel der Leiste (3.4.13, dein Punkt 3):** Aus zwei Aufnahmen desselben Fensters in beiden Höhen wird abgelesen, welche Zeilen oben stehen bleiben und welche mit der Unterkante wandern (`ui/stage_learn.h`). Beim **ersten** Wechsel eines Fensters fehlt die zweite Höhe noch, dort wird weiter geschätzt.
- **Zwei Fenster werden drei (3.4.13, Fehler vom Inhaber):** Das vorhandene Fenster gab erst unten nach und rutschte dann. Jetzt bleibt seine Unterkante von Anfang an stehen.

**Bitte:**

1. Den neuesten Stand von `claude/hopeful-hawking-o9gl6i` mit MSVC bauen. Fehler und Warnungen sofort melden.
2. Zwei Fenster nebeneinander, Leiste zehnmal aus und ein, mit einem Fenster, das unten ein Eingabefeld hat (Chat, VS Code). Um wie viele px springt der untere Inhalt beim ersten und ab dem zweiten Wechsel?
3. Zwei Fenster nebeneinander, ein drittes links und rechts, oben und unten dazu. Bleibt die Kante stehen, die stehen bleiben soll? Kommt das dritte gleichzeitig?
4. Dieselben Abläufe wie in Bericht 011: Browser rechts, links ein Dateifenster herein und wieder zur Leiste; danach gespiegelt. Je fünfmal. Wie weit wandert die äußere Kante, und gibt es noch ein Bild mit zwei Fassungen?
5. Ist der Wechsel auf die neue Fassung jetzt als harter Sprung oder als Blitz zu sehen? In welchem Bild der Bewegung liegt er, und um wie viele px versetzt sich der Inhalt?
6. Wie oft steht beim Browser `its frames do not come`, und wie lange nach dem Anfang der Bewegung? Wenn du siehst, warum seine Bilder ausbleiben, ist das die wertvollste Antwort: Dann käme die neue Fassung früher.
7. Die zehn Läufe Start und Beenden und die 30 Wechsel der Leiste mit zwei Fenstern aus Auftrag 011, sobald keine Instanz des Inhabers läuft. Kommt noch eine Zeile `did not come within`?

Regeln wie bisher: Der Windows-Explorer wird nicht beendet, nichts installieren, keine fremden Prozesse beenden, keinen Lauf starten, solange dafür eine WuYou-Instanz des Inhabers beendet werden müsste. Privates bleibt auf dem PC. Ergebnis in `bericht-012.md`.
