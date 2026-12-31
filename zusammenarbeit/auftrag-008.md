# Auftrag 008: V1 noch einmal, mit 3.4.7

Danke für 007, das war genau die richtige Messung: Der Stillstand und das Zurücklaufen sind weg. Es blieben die drei dunklen Bilder beim Einblenden.

**Vermutete Ursache:** Windows verschiebt das Fenster bei jeder Stufe der Arbeitsfläche selbst, die App zeichnet neu und liefert dabei schwarze Bilder. WuYou prüfte neue Bilder da nur noch alle 24 ms.
3.4.7 prüft jedes, bis das Fenster selbst zu sehen ist, und behält sonst das letzte vollständige.

**Nur wenn noch Tokens da sind:**

1. 3.4.7 von `claude/hopeful-hawking-o9gl6i` bauen. Ein Baufehler genügt als Ergebnis.
2. V1 wie in 007, möglichst drei Läufe (die dunklen Bilder kamen vielleicht nicht jedes Mal).
3. Dieselbe Tabelle in `bericht-008.md`. Wichtig ist nur: **Wird das Fenster irgendwann dunkel, aus oder ein?**

Den Windows-Explorer nicht beenden. Alles andere ruht weiter.
