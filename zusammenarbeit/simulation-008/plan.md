# Simulationsplan zu Auftrag 008

Vor dem Lauf festgelegt. Ziel ist eine kleine Auswahl, die sowohl falsche Zwischenbilder als auch stockende oder unstetige Bewegung sichtbar macht. Die Eingaben sind künstlich. Es werden keine Benutzerfenster gelesen.

| Ablauf | Fenster | Oberfläche | Takt | Zusätzlicher Übergang |
|---|---|---|---|---|
| A | maximiert, Leiste aus und ein | hell | 165 Hz | zur Karte und zurück |
| B | maximiert, Leiste aus und ein | dunkel | 60 Hz | zur Karte und zurück |
| C | Fenster neu anordnen | hell | 60 Hz | Zielwechsel während der Bewegung |
| D | Fenster neu anordnen | dunkel | 165 Hz | Zielwechsel während der Bewegung |

Vier Abläufe sind das Minimum für die paarweise Abdeckung dieser drei binären Merkmale. Schon Fensterart und Takt verlangen vier Kombinationen. Das prüft keine beliebigen Dreifachwechselwirkungen. Jeder Ablauf enthält beide Richtungen. Gleiche Eingaben für 3.4.6 und 3.4.7. Die unveränderten Bewegungsfunktionen brauchen nur einmal ausgeführt zu werden.

1. Bildwahl. Im bewegten Zustand, bei der Übergabe an Windows und beim Landen gezielt ein fehlerhaftes Bild zwischen korrekten Bildern anbieten. Vollständig schwarz, weiß, unten unvollständig, vorläufige Größe. Zusätzlich ein gültiges Bild und ein verspätetes Ergebnis als Kontrolle. Messen, ob der Code das Bild zur Anzeige übernimmt und das Folgebild akzeptiert. Grenzfälle gezielt variieren, wenn sie einen Unterschied erklären.
2. Bewegung. Fenster größer und kleiner, Kartenflug in beide Richtungen, Umkehr und erneuter Zielwechsel, verzögerter Bildaufbau und Menü öffnen und schließen. Sollkurve mit einer unterbrochenen Bildfolge vergleichen. Prüfen auf Sprünge genau beim Umschalten, längste Pause und größten Schritt während der Bewegung, Gegenbewegung sowie Zielfehler. Geplantes Federn und Wege in zwei Phasen getrennt beurteilen.
3. Gegenprobe. Bereits gemessene drei dunkle Bilder von 3.4.6 erneut auswerten. Nur bei freier Messfläche und nach der Ruheprüfung den V1-Versuch mit 3.4.7 wiederholen. Keine Installation oder Änderung an Explorer. Keine Häufigkeit im Alltag aus künstlich eingespeisten Fehlern ableiten.
