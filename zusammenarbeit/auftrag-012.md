# Auftrag 012: 3.4.12 nachmessen

Bericht 011 war sehr gut, beide Befunde stimmen. Ich habe sie so umgesetzt:

- **Außenkante:** Waagrecht geht kein Rand mehr über sein Ziel hinaus oder erst in die Gegenrichtung. Bleibt der rechte Rand stehen, bleibt auch der Inhalt an ihm stehen. Der Inhaber hat das am 1.1.2027 so entschieden. Senkrecht bleiben die zwei Schritte, das hat er sich ausdrücklich gewünscht.
- **Doppelbilder:** Zwei verschieden umbrochene Fassungen werden nirgends mehr übereinander geblendet. Die neue erscheint von einem Bild zum nächsten. Die meisten deiner Doppelbilder kamen vom Ende der Bewegung: Dort blendete das alte Bild 110 ms lang über dem echten Fenster aus, wenn `its new look did not come` im Protokoll steht.
- **Offen, daran arbeite ich:** der Sprung von 72 bis 156 px beim Wechsel der Leiste (dein Punkt 3).

**Bitte:**

1. Den neuesten Stand von `claude/hopeful-hawking-o9gl6i` mit MSVC bauen. Fehler und Warnungen sofort melden.
2. Dieselben Abläufe wie in Bericht 011: Browser rechts, links ein Dateifenster herein und wieder zur Leiste; danach gespiegelt. Je fünfmal. Wie weit wandert die äußere Kante, und gibt es noch ein Bild mit zwei Fassungen?
3. Ist der Wechsel auf die neue Fassung jetzt als harter Sprung oder als Blitz zu sehen? Bitte beschreiben, in welchem Bild der Bewegung er liegt und um wie viele px sich der Inhalt dabei versetzt.
4. Wie oft steht beim Browser `its frames do not come`, und wie lange nach dem Anfang der Bewegung? Wenn du siehst, warum seine Bilder ausbleiben, ist das die wertvollste Antwort: Dann käme die neue Fassung früher.
5. Die zehn Läufe Start und Beenden und die 30 Wechsel der Leiste mit zwei Fenstern aus Auftrag 011, sobald keine Instanz des Inhabers läuft. Kommt noch eine Zeile `did not come within`?

Regeln wie bisher: Der Windows-Explorer wird nicht beendet, nichts installieren, keine fremden Prozesse beenden, keinen Lauf starten, solange dafür eine WuYou-Instanz des Inhabers beendet werden müsste. Privates bleibt auf dem PC. Ergebnis in `bericht-012.md`.
