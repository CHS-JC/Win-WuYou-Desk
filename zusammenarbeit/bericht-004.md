# Auftrag 004 – Windows-Labor

## Bau und Vorbereitung

Die Arbeit ist wieder aufgenommen. Für die A05-Reihe gilt der Nachtrag mit 3.4.3. Für das schnelle Umschalten mit zwei Fenstern liegt zusätzlich 3.4.4 bereit. Noch kein gültiger neuer Desktoplauf und keine neue Versionsmeldung aus core.log. Die Eingabeprüfung hat bisher alle Versuche vor dem Start der Testinstanz gestoppt.

Getrennte Arbeitskopien mit derselben lesenden Knopfabfrage in Bar::OnInput wie bei A05. Befehl jeweils `tools/build.ps1 -Ninja -Development -NoPackage`. Alle drei Protokolle enden mit „native build ready“, keine MSVC-Fehler oder Warnungen. SHA-256 per Get-FileHash der jeweiligen Entwicklungs-EXE.

| Stand | Lokales Protokoll | SHA-256 |
|---|---|---|
| 78132b6 (3.4.2) | nach342.log | F1AC7084E4EF52FC10C66C067ACAEDAD182650D1C95BC3A183BFF10EE89107EA |
| bb649ef (3.4.3) | nach343.log | E3F2A8C1371848C6EB83859578FE2F1D54114A021BCCF2C6DE210C7129A16142 |
| 0e76031 (3.4.4) | nach344.log | 6AC88B9C92707A6EE67733007200170394E627C2E62D971C156315AF5CD48018 |

Der lokale Betreuer prüft beim Aufräumen das ursprüngliche Prozesshandle, den EXE-Pfad und den eigenen Datenordner. Nach 15 Sekunden ist eine lokale Stapeldiagnose für den eigenen Testprozess vorgesehen. Die Wiederherstellung der installierten Instanz prüft Host und Leiste. `py check004.py` bestand mit simuliertem Timeout, falschem Pfad, falschem Kindprozess, fehlgeschlagenem Beenden und Wiederanlauf. Die Stapeldiagnose selbst ist noch nicht im Hänger erprobt.

## Kontrolle der Auswertung und Nachtrag

Der erneute Durchlauf der Auswertung über die alten Kantenwerte (`py werte004.py A05 pilotA03`, lokale Original-CSV des Bildwächters, Zeit ab WM_LBUTTONUP) ergibt für [A05 aus](messwerte-003/A05-aus.csv) 1412,3815 ms von y=1304 bis 1308 und für [Pilot ein](messwerte-003/pilotA03-ein.csv) 230,2293 ms von y=1428 bis 1408. Damit reproduziert die Auswertung die beiden in 003 gemeldeten Lücken. Der Wechsel zwischen innerer Statuskante und Bildschirmrand zählt nicht als Sprung.

Für den Nachtrag ist eine lokale Variante von `tests/desktop-lab/TestApp.cs` gebaut. Sie öffnet zwei leere Fenster im selben Prozess. Geplant sind eine Messung des sichtbaren Bereichs des unteren Fensters abseits der Überdeckung und eine parallele Aufzeichnung seiner Position, Sichtbarkeit und Minimierung. Gruppe und Andocken sind noch offen.

Für 003 C ist auch der separate Explorer-Bau zu 0e76031 mit `cargo build --release --locked --offline -p wuyou-files` erfolgreich (explorer344.log, SHA-256 per Get-FileHash CB2C262AF4964CC22B4CA67603456CFA47857607B74C2B61EBF62E876F5DF4C5). Die Dateivorgänge sind noch nicht gemessen.

## Entscheidung nötig

Bei A05 war der Modus „off“ eingestellt, im damaligen core.log steht jedoch „explorer: it stays“. Windows-Explorer lief also weiter. Die neuen Laborläufe verwenden explizit „normal“, damit er weiterläuft. Der Zustand ist für die A05-Reihe ähnlich, die Einstellung ist verschieden. Ein Test mit tatsächlich beendetem Explorer würde nach `native/core/shell/explorer_rest.h` einen fremden Prozess beenden und berührt Regel 2. Für den speziellen Absturz mit „Closed“ bitte eine separate Testmaschine oder eine ausdrückliche Entscheidung des Inhabers vorsehen. Der Versuch mit laufendem Explorer kann diesen Fall nicht ausschließen.
