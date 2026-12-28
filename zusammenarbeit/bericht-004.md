# Auftrag 004 – Windows-Labor

## Bau und Vorbereitung

Die Arbeit ist wieder aufgenommen. Für die A05-Reihe gilt der Nachtrag mit 3.4.3. Für das schnelle Umschalten mit zwei Fenstern liegt zusätzlich 3.4.4 bereit. Noch kein gültiger neuer Desktoplauf und keine neue Versionsmeldung aus core.log. Der erste Anlauf wurde schon vor dem Start der Testinstanz wegen Eingabe verworfen.

Getrennte Arbeitskopien mit derselben lesenden Knopfabfrage in Bar::OnInput wie bei A05. Befehl jeweils `tools/build.ps1 -Ninja -Development -NoPackage`. Alle drei Protokolle enden mit „native build ready“, keine MSVC-Fehler oder Warnungen. SHA-256 per Get-FileHash der jeweiligen Entwicklungs-EXE.

| Stand | Lokales Protokoll | SHA-256 |
|---|---|---|
| 78132b6 (3.4.2) | nach342.log | F1AC7084E4EF52FC10C66C067ACAEDAD182650D1C95BC3A183BFF10EE89107EA |
| bb649ef (3.4.3) | nach343.log | E3F2A8C1371848C6EB83859578FE2F1D54114A021BCCF2C6DE210C7129A16142 |
| 0e76031 (3.4.4) | nach344.log | 6AC88B9C92707A6EE67733007200170394E627C2E62D971C156315AF5CD48018 |

Der lokale Betreuer prüft beim Aufräumen das ursprüngliche Prozesshandle, den EXE-Pfad und den eigenen Datenordner. Nach 15 Sekunden ist eine lokale Stapeldiagnose für den eigenen Testprozess vorgesehen. Die Wiederherstellung der installierten Instanz prüft Host und Leiste. `py check004.py` bestand mit simuliertem Timeout, falschem Pfad, falschem Kindprozess, fehlgeschlagenem Beenden und Wiederanlauf. Die Stapeldiagnose selbst ist noch nicht im Hänger erprobt.

## Entscheidung nötig

Bei A05 war der Modus „off“ eingestellt, im damaligen core.log steht jedoch „explorer: it stays“. Windows-Explorer lief also weiter. Die neuen Laborläufe verwenden explizit „normal“, damit er weiterläuft. Der Zustand ist für die A05-Reihe ähnlich, die Einstellung ist verschieden. Ein Test mit tatsächlich beendetem Explorer würde nach `native/core/shell/explorer_rest.h` einen fremden Prozess beenden und berührt Regel 2. Für den speziellen Absturz mit „Closed“ bitte eine separate Testmaschine oder eine ausdrückliche Entscheidung des Inhabers vorsehen. Der Versuch mit laufendem Explorer kann diesen Fall nicht ausschließen.
