# Auftrag 003 – Windows-Labor

## Bau und Messaufbau

Beide unveränderten Stände in getrennten Git-Arbeitsordnern mit `tools/build.ps1 -Ninja -Development -NoPackage` gebaut. Beide enden mit „native build ready“. Keine MSVC-Fehler oder Warnungen im jeweiligen Buildprotokoll. SHA-256 per Get-FileHash vor den Messzusätzen.

| Stand | Protokoll lokal | SHA-256 WuYou.exe |
|---|---|---|
| da723b8 | vor003.log | 0356BEB147F5D81CD104D780DD0B124342CC3B36CA50EF24D34E3062632D91A9 |
| 97be838 | nach003.log | F5970B6A41A003A7D78D92EB3E0DB9E5A3D1E7EAF719E1D6816A9DBE7B150129 |

## A – Maximiertes Fenster

Zusätzlich beide Arbeitskopien mit derselben rein lesenden Abfrage der Knopfmitte in Bar::OnInput gebaut. Der Test sendet die Mausnachrichten an das geprüfte Eingabefenster der Testinstanz. Keine Änderung an stage_* oder patient_call. Für die Unterkante berechnet eine lokale Bildwächter-Variante pro Zeile den mittleren RGB-Wert und sucht den stärksten Kontrastsprung. `kante003.exe --verify` erkennt alle 239 synthetischen Kantenpositionen. Die reale Zuordnung zur Fensterkante muss noch gegen Start- und Endposition geprüft werden. Normale Aufnahme und --debug-capturable mit remoteVisible=true getrennt auswerten.

Noch keine belastbaren Windows-Messungen für A bis D. Während des Baus laufende Eingaben am PC. Die Simulation ist damit noch nicht bestätigt. Für C ist ein separater Bau des Rust-Explorers nötig, da -NoPackage nur die nativen Ziele baut.

## C – Explorer

Der separate Build von 97be838 mit „cargo build --release --locked -p wuyou-files“ im Rust-Ordner ist erfolgreich (explorer003.log, SHA-256 92611090B5EFF0D06619D17EF24C1AC356D1046E0B8AE9EF8862E4AEE2277736). Für die Isolation der Explorer-Daten sieht rust/common/src/lib.rs WUYOU_DATA_DIR vor. Die Lösch- und Entpacktests stehen noch aus.

### Aktualisierung auf 3.4.1

Nach dem Versionswechsel auf a27c141 wurde die Nachher-Kopie mit derselben Knopfabfrage neu gebaut (nach341.log, keine MSVC-Warnung). Vorher 3.4.0, nachher 3.4.1 laut FileVersion der beiden Entwicklungs-EXEs. Der Versionsmarker im core.log ist erst ab a27c141 vorhanden. Noch kein Messlauf mit diesem Marker. Die ersten beiden Startversuche endeten vor dem Testfenster, einmal wegen Zeitüberschreitung beim Beenden der installierten Instanz und einmal wegen Eingabe. Installierte Instanz wieder geprüft.

Explorer 3.4.1 separat erfolgreich gebaut (explorer341.log, gleicher Cargo-Befehl, SHA-256 BBA858FD8CD3CF0DA15DA1941F61111EB35088A5E8BA40A438B6BE1F6A26B6F0).
