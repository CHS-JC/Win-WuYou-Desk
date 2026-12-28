# Auftrag 003 – Windows-Labor

## Dringender Zwischenbefund A – WuYou 3.4.1

**Der Stillstand ist noch da.** a27c141 mit Abfrage der Knopfmitte, erste Versionsmeldung „core: WuYou 3.4.1“ in [Pilot](messwerte-003/pilotA03-log.csv) und [A05](messwerte-003/A05-log.csv). Leeres maximiertes Notepad, automatische Kartenleiste, 2560 × 1440, 165 Hz, --debug-capturable und remoteVisible=true. Messung ab WM_LBUTTONUP, QPC 10 MHz. Einblenden per Nachricht an den Knopf der weggefahrenen Leiste ohne vorheriges Hervorholen mit dem Mauszeiger. Kein Vergleich mit der normalen Aufnahme oder Vorversion bisher.

| Ausschnitt | Fensterkante im Bildwächter | Stage Flight laut core.log |
|---|---|---|
| [A05 aus](messwerte-003/A05-aus.csv), 14:28:09.850 | y=1302 → 1304 nach 5,122 ms, dann erst nach 1417,504 ms weiter auf 1308. **1412,382 ms Stillstand**, keine verpassten DDA-Updates ab Klick. | 83 Bilder in 1932 ms, längste Lücke 1384,8 ms, langsamster Paint 5,1 ms |
| [Pilot ein](messwerte-003/pilotA03-ein.csv), 14:26:38.923 | y=1428 von +125,477 bis +355,706 ms, dann 1408. **230,229 ms Stillstand**, kein DDA-Verlust. | 76 Bilder in 786 ms, längste Lücke 227,6 ms |
| [Pilot aus](messwerte-003/pilotA03-aus.csv) | Abweichende Ausgangslage y=1230, wechselnde Kontrastkante, nicht für den Serienvergleich verwenden. | längste Lücke 539,3 ms |

**Zuordnung.** A05 aus, Stage Flight 0x805D (kReleaseMessage, RunReleases) endet 14:28:10.830 nach 953 ms. Darin vier Meldungen zu Explorer mit 281, 326, 143 und 119 ms. Die Kante bewegt sich erst um 14:28:11.268 weiter, also 438 ms nach Rückkehr. Diese Aufrufe erklären allein nicht die ganze Pause. Pilot ein, 0x805D endet nach 303 ms um 14:26:39.248, Explorer meldet 181 ms Wartezeit. Für die nächste Diagnose bitte in PatientCall pro Aufruf synchroner Pfad vs. Worker, Zahl tatsächlich weitergeleiteter WM_SURFACE_FRAME und größte Dispatch-Lücke loggen. Zusätzlich in Surface zwischen Paint und bloßer Invalidierung unterscheiden. Nicht aus der Dauer von DispatchMessage allein auf fehlende Bilder schließen.

**Zweiter Fehler beim Beenden.** In A05 ein meldet Stage Flight 1291,0 ms Lücke. Der untere Rand stand bei der Endprüfung auf y=2733 außerhalb des Bildschirms, daher kein gültiger Durchlauf. Beim Aufräumen registrierte der Host WM_CLOSE um 14:28:14.416. Das Hostfenster verschwand, der Testprozess blieb nach --exit und weiteren 45 s aktiv. Nach Prüfung von PID, EXE und Testdatenordner nur diesen Laborprozess beendet, Guard abgewartet, installierte Instanz neu gestartet und geprüft. Kein Nachweis eines ursächlichen Zusammenhangs. Bitte den Shutdown-Pfad einschließlich ausstehender Worker-Aufrufe prüfen, bevor die lange Serie mit diesem Stand wiederholt wird.

Die CSV enthält nur Zahlen und Zeiten. Spalte kante_y = stärkster RGB-Kontrast über 36 Pixel Breite ab x=2493 bzw. 2500, y=1200–1439. Am Bildschirmrand kann eine innere Kante übernehmen. Deshalb kein Gesamt-Maximalsprung über diesen Übergang. Die Messungen sind Einzelbefunde und kein abgeschlossener Vorher-Nachher-Vergleich.

## Bau und Messaufbau

Beide unveränderten Stände in getrennten Git-Arbeitsordnern mit `tools/build.ps1 -Ninja -Development -NoPackage` gebaut. Beide enden mit „native build ready“. Keine MSVC-Fehler oder Warnungen im jeweiligen Buildprotokoll. SHA-256 per Get-FileHash vor den Messzusätzen.

| Stand | Protokoll lokal | SHA-256 WuYou.exe |
|---|---|---|
| da723b8 | vor003.log | 0356BEB147F5D81CD104D780DD0B124342CC3B36CA50EF24D34E3062632D91A9 |
| 97be838 | nach003.log | F5970B6A41A003A7D78D92EB3E0DB9E5A3D1E7EAF719E1D6816A9DBE7B150129 |

## A – Maximiertes Fenster

Zusätzlich beide Arbeitskopien mit derselben rein lesenden Abfrage der Knopfmitte in Bar::OnInput gebaut. Der Test sendet die Mausnachrichten an das geprüfte Eingabefenster der Testinstanz. Keine Änderung an stage_* oder patient_call. Für die Unterkante berechnet eine lokale Bildwächter-Variante pro Zeile den mittleren RGB-Wert und sucht den stärksten Kontrastsprung. `kante003.exe --verify` erkennt alle 239 synthetischen Kantenpositionen. Die reale Zuordnung zur Fensterkante muss noch gegen Start- und Endposition geprüft werden. Normale Aufnahme und --debug-capturable mit remoteVisible=true getrennt auswerten.

Die vollständigen Serien A bis D stehen noch aus. Für C ist ein separater Bau des Rust-Explorers nötig, da -NoPackage nur die nativen Ziele baut.

## C – Explorer

Der separate Build von 97be838 mit „cargo build --release --locked -p wuyou-files“ im Rust-Ordner ist erfolgreich (explorer003.log, SHA-256 92611090B5EFF0D06619D17EF24C1AC356D1046E0B8AE9EF8862E4AEE2277736). Für die Isolation der Explorer-Daten sieht rust/common/src/lib.rs WUYOU_DATA_DIR vor. Die Lösch- und Entpacktests stehen noch aus.

### Aktualisierung auf 3.4.1

Nach dem Versionswechsel auf a27c141 wurde die Nachher-Kopie mit derselben Knopfabfrage neu gebaut (nach341.log, keine MSVC-Warnung). Vorher 3.4.0, nachher 3.4.1 laut FileVersion der beiden Entwicklungs-EXEs. Der Versionsmarker im core.log ist erst ab a27c141 vorhanden. Marker jetzt in beiden Pilotprotokollen bestätigt. Die ersten beiden Startversuche endeten vor dem Testfenster, einmal wegen Zeitüberschreitung beim Beenden der installierten Instanz und einmal wegen Eingabe. Installierte Instanz wieder geprüft.

Explorer 3.4.1 separat erfolgreich gebaut (explorer341.log, gleicher Cargo-Befehl, SHA-256 BBA858FD8CD3CF0DA15DA1941F61111EB35088A5E8BA40A438B6BE1F6A26B6F0).


## D – Ruhezeit, WuYou 3.4.1

Erste Versionsmeldung im lokalen core.log vom 28.12.2026 um 14:34:42.044 „core: WuYou 3.4.1“. Entwicklungsbuild a27c141 mit identischer Knopfabfrage, automatische Kartenleiste, normaler Aufnahmemodus, ohne Bildwächter. Keine Eingabe im Messintervall. [Rohwerte](messwerte-003/ruhe.csv) aus GetProcessTimes, GetProcessHandleCount und QueryPerformanceCounter für den WuYou-Hauptprozess ohne Guard, QPC-Frequenz 10 MHz.

| Messpunkt | Kernelzeit (s) | Benutzerzeit (s) | CPU gesamt (s) | Handles |
|---|---:|---:|---:|---:|
| Anfang | 3,046875 | 2,578125 | 5,625000 | 1589 |
| Ende | 5,515625 | 5,093750 | 10,609375 | 1569 |

In 300,005 s verstrichener Zeit verbrauchte der Prozess 4,984375 CPU-Sekunden, im Mittel 1,66 % eines logischen Prozessors. Die Handle-Zahl sank um 20. Ein einzelnes Intervall schließt langfristiges Wachstum nicht aus. Das Beenden nach diesem Ruhelauf gelang regulär. Die installierte Version wurde anschließend anhand von EXE-Pfad, Hostfenster und Taskleiste geprüft.
