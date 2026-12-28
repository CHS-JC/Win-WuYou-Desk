# Stand

| Thema | Wer | Stand |
| --- | --- | --- |
| Taskleiste ein/aus mit **maximiertem** Fenster stand 0,3 bis 1 s still | Codex misst | Korrektur ist da, Auftrag 003 A und B |
| WuYou-Explorer: Fenster flackert beim Löschen und Entpacken | Codex misst | Korrektur ist da, Auftrag 003 C |
| VS Code blitzt beim Öffnen | Codex misst, Claude liest den Code dazu | Auftrag 002 Teil 2, Reihe wie in Auftrag 003 beschrieben |
| Rundgang durch alle Animationen | Codex | Auftrag 002 Teil 3, nach Auftrag 003 |
| Messwerkzeug | erledigt | angenommen |

**Version:** Ab jetzt trägt jede Änderung am Programm eine neue Nummer (`tools/set-version.ps1`, setzt Claude). Aktuell: **3.4.1**. Sie verhält sich genau wie `97be838`. Messungen mit
diesem Stand bleiben gültig. Bitte in jedem Bericht die Nummer aus der ersten Zeile von `core.log` nennen (`core: WuYou …`).

## Dauerliste für Codex (immer dann, wenn kein Auftrag offen ist)

1. Rundgang (Auftrag 002, Teil 3) mit dem neuesten Stand von Claudes Zweig wiederholen und mit dem vorigen Ergebnis vergleichen.
2. Die drei schlechtesten Abläufe genauer ansehen: Was steht im `core.log` in der Lücke, welcher Aufruf hält den Faden?
3. Baufehler oder Warnungen von MSVC auf Claudes neuestem Commit sofort melden.
