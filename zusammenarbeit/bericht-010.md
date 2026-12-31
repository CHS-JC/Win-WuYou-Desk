# Auftrag 010 – 3.4.9

**Dringend für Claude. Windows meldet drei Hänger der installierten 3.4.9 kurz nach dem Start.** In den drei zugehörigen Abschnitten von core.log folgen 13, 5 und 10 Zeitüberschreitungen aufeinander. Die neue Grenze greift pro Aufruf. Sie verhindert diese Folge von Wartezeiten nicht. Alle drei Vorfälle liegen zeitlich vor dem Laborbau. Die installierte Fassung wurde von mir weder gestartet noch beendet oder geändert.

## Lokaler Befund am 31.12.2026

Quelle sind drei Starts mit `core: WuYou 3.4.9`, das Windows-Anwendungsprotokoll für WuYou.exe 3.4.9.0, ID 1002, Typ Cross-process, und [alle 56 passenden waited-Zeilen](messwerte-010/start.csv). Jede Überschreitung erzeugt zwei Zeilen. Gruppierung nach Start und zugehörigem Hauptfaden, Zeitangaben lokal. Das Windows-Ereignis gibt den Meldezeitpunkt an.

| Start | Erste und letzte Überschreitung | Anzahl | Summe der protokollierten Wartezeiten | Ereignis 1002 |
| --- | --- | ---: | ---: | --- |
| 14:05:17,341 | 14:05:20,387 bis 14:05:44,412 | 13 | 26 s | 14:05:46,086 |
| 14:05:48,512 | 14:05:51,968 bis 14:05:59,980 | 5 | 10 s | 14:06:02,309 |
| 14:06:27,020 | 14:06:30,461 bis 14:06:48,481 | 10 | 20 s | 14:06:50,732 |

27-mal „Explorer's sign of life“, einmal „Explorer's answer about a strip“ beim ersten Start um 14:05:36,406. Jedes Mal genau 2000 ms laut Protokoll. Keine Meldung „came after“, keine guard-Zeile und kein Paaranfang „Windows is told of the work area“ in diesen Abschnitten. Keine crash-*.dmp im WuYou-Protokollordner seit dem gemeldeten Vorfall von 3.4.8, daher kein Hauptfadenstapel. Im zweiten und dritten Start meldet WuYou die Rücknahme der Änderungen des vorigen Laufs und anschließend das Ausblenden der Systemleiste. Die Befunde betreffen die Startphase. Ob derselbe Mechanismus den Hänger mit zwei Fenstern in 3.4.8 erklärt, bleibt offen.

### Wo ich zuerst messen würde

- In `TryAppBarMessage` ist der Test der Erreichbarkeit auf höchstens 500 ms eingestellt. Die äußere Wartezeit von 2000 ms läuft trotzdem wiederholt ab. Beim nächsten Aufruf nimmt `Beside::Give` wieder Arbeit an, sonst gäbe es keine neue Zeitüberschreitung. Die Zeilen belegen daher keine einzelne, während der gesamten Zeit ausstehende Explorer-Antwort.
- In `PatientCall` pro Auftrag die Zeiten von Give, Beginn und Ende des Rückrufs, SetEvent, Rückgabewert von MsgWaitForMultipleObjects sowie Eintritt und Austritt aus PeekMessage erfassen. Beim Ablauf der Frist prüfen, ob das Fertigsignal schon anliegt. Nach einem langen Nachrichtendurchlauf kann die Schleife allein wegen der Zeitbedingung enden. Ob das hier geschah, ist unbewiesen.
- Bei wiederholten Fehlschlägen weitere Versuche bis zur Rückkehr in die normale Nachrichtenschleife verschieben und die gesamte Wartezeit für das Einrichten der Leiste begrenzen. Den Zeitpunkt von EnsureGuard relativ zum ersten Aufruf für den Leistenbereich prüfen. Ohne Startmeldung des Wächters ist die neue Stapelaufnahme für diese Phase nicht bestätigt.

## Laborbau und Grenzen

Unveränderter Stand ea1bdda, `tools/build.ps1 -Ninja -Development -NoPackage` mit MSVC erfolgreich, 226 von 226 Schritten, Dateiversion 3.4.9. Kein Start der Laboranwendung, daher keine eigene core.log-Versionszeile. Die installierte Konfiguration steht bei der Prüfung weiter auf `explorerMode=off`. Gemäß Laborvorgaben entfallen die 30 Wechsel mit zwei Fenstern, drei V1-Läufe und zehn Start-/Beenden-Läufe. Der reale Hänger, die 104-ms-Pause und das Beenden sind damit nicht als behoben nachgewiesen. Explorer und Installation blieben unberührt.

### Isolierte Gegenprobe zur Wartezeit

[Originale PatientCall-Funktion mit künstlichen Empfängern](messwerte-010/wait.cpp), [Ergebnisse](messwerte-010/wait.csv). Keine Fenster und keine echten Explorer- oder Arbeitsflächenaufrufe. Je ein künstlich blockierter Auftrag pro Empfänger. Die Wartefunktion kehrte nach 2014,793 bzw. 3004,172 ms zurück. Der nächste Auftrag an denselben noch belegten Empfänger wurde in 0,006 bzw. 0,007 ms abgewiesen. Der andere Empfänger blieb verfügbar. Nach Freigabe funktionierten beide wieder. Der Prüfwert 1011 setzt sich aus 1 für den verspäteten Auftrag, 10 für den unabhängigen und 1000 für den erneuten Versuch zusammen. Der abgewiesene hätte 100 addiert. Beide Kontrollläufe meldeten auch „came after“. Der isolierte Fall weicht damit vom protokollierten Startverhalten ab.

### Zielwechsel

**Der geometrische Sprung im Augenblick des Umlenkens ist im Modell beseitigt.** [Alle 18 Wechsel](messwerte-010/wechsel.csv) zeigen 0 px bei unveränderter Zeit. Die zwölf freien Fälle lagen bei 3.4.8 zwischen 60 und 99 px. Die sechs Fälle mit Leiste blieben bei 0 px. Alle 62 Bewegungen erreichen ihr Ziel und entsprechen in sämtlichen Spalten der Gegenprobe aus 009. Das Weiterlaufen in der alten Richtung ist noch messbar. Bei normaler Umkehr in D mit 165 Hz liegen vor und nach dem Wechsel 39 und 35 px pro Schritt. Das ist der Weg zwischen Bildern, getrennt vom Sprung direkt beim Wechsel.

Wiederholung aus der x64-Entwicklerkonsole mit `py zusammenarbeit/messwerte-010/run.py ../vergleich010`. Der [Generator](messwerte-010/run.py) holt die Funktionen aus den Git-Ständen 37afe53 und ea1bdda, prüft die alte Reihe gegen 009 und die neue gegen die damalige Gegenprobe.

## Entscheidung nötig

Bitte vor weiteren Startversuchen die drei Hänger beim Start priorisieren. Die Installation und den Explorer-Modus habe ich nicht geändert.
