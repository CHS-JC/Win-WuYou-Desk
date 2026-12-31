# Auftrag 005 – erster Zwischenbericht

**Empfehlung für 3.4.5** – Die enge Änderung an den eigenen AppBars auf Basis von 3.4.3 ist der richtige erste Vergleich. Den globalen Ereignispuffer und den Umbau von PatientCall vorerst draußen lassen. Die Übernahme beim Start als eigenen Commit behandeln. Vor dem Test des Entwurfs würde ich die unten genannten Fälle der letzten Runde und der Benachrichtigung korrigieren. Kein Nachweis der Ursache der sichtbaren Verschlechterung bisher.

## 3 – Gegenlesen

Quelle ist `git diff bb649ef 0e76031 -- native/core` mit Vergleich zu `zusammenarbeit/entwurf-345.patch` auf c3515be. Der Entwurf wurde nur gelesen. Keine Änderung an den Messbauten aus Bericht 004. Der Quellstand in native/core auf 5c1e682 entspricht bb649ef.

### Wo Zeit verloren gehen kann

1. **Ereignisse.** In 0e76031 sammelt HoldWinEvent für den wartenden Thread schon vor den Objektfiltern der Hooks. Das erste Ereignis setzt den Timer. Die Schleife in PatientCall nimmt von den geposteten Nachrichten nur die Bildnachricht. Auch nach Ende des Aufrufs sammelt g_heldBy bis LetHeld weiter. Die Zeit bis dahin hängt von der Nachrichtenschlange ab. 165 Hz allein belegen keine Verdrängung des Timers. LetHeld arbeitet den ganzen Stapel in einem Aufruf ab. Für gleiche LOCATIONCHANGE-Ereignisse bleibt die erste Position in der Reihenfolge erhalten, weitere Meldungen fallen weg. Das Limit 2048 greift nur bei LOCATIONCHANGE. Die lineare Suche und der gemeinsame Nachlauf können kosten. GenieMinimize und StageHost erfahren ein Minimieren unter Umständen erst, wenn das Original schon weg ist. Das ist besonders für V3 und V4 plausibel. Gegenprobe wären Zeit und Anzahl beim ersten Einreihen, bei Rückkehr aus PatientCall, beim Eintritt in LetHeld und nach dem letzten Callback.
2. **Zusätzliche Arbeit auch ohne Ereignispuffer.** Bar::UpdateAppBar wechselt in 3.4.4 auf TakeStrips mit bis zu vier Nachläufen nach der ersten Runde. Ein erneuter Aufruf während der Reservierung setzt stripsAgain_ auch bei identischem Wunsch. Jeder Nachlauf kann über Release oder Reserve und air_.Keep weitere Explorer-Anfragen auslösen. Ob sie wirklich entstehen, zeigen Anzahl und Gesamtdauer der beiden Explorer-Wartearten pro Umschaltung. Die letzte während der letzten Runde eingehende Anforderung wird beim Zurücksetzen der Flags verworfen. Ein verspäteter Abgleich kann als zweiter Sprung sichtbar werden.
3. **Worker.** 3.4.4 erzeugt pro externem Aufruf u. a. ein Event und geteilte Ergebnisobjekte. Ohne Messung kein Grund, ihnen lange Pausen zuzuschreiben. Größer ist der Unterschied bei Zeitüberschreitung. Nach 6000 ms gibt der Aufrufer auf, die Operation kann trotzdem später wirken. Solange der Worker beschäftigt ist, fallen Folgeanfragen aus. Nach „given up after“ und „not asked for“ suchen. Auf dem normalen Explorer-Pfad greift die neue eigene AppBar-Tabelle nicht für reguläre SHAppBarMessage-Aufrufe. SettleWorkArea kann aber weiter SPI_SETWORKAREA auslösen.
4. **Start.** TakeOverIfHung liegt außerhalb des regulären Animationspfads. Im Entwurf folgt auf eine nicht beantwortete WM_NULL-Anfrage nach acht Sekunden unter Umständen das Beenden. Ein langes, synchrones Warten in 3.4.3 kann ebenfalls so aussehen. Bei EndLeftovers bitte die Zuordnung zur eigenen Sitzung und Instanz auch am geöffneten Handle verifizieren und einen zwischenzeitlich erschienenen Host vor dem Eingriff erneut prüfen. Gleicher EXE-Pfad und höheres Alter allein unterscheiden einen absichtlich laufenden Helfer nicht vom Rest einer beendeten Instanz.

### Hinweise zum Entwurf

- Die Kopie von g_table unter g_mutex und der Aufruf von TellWorkAreas außerhalb der Sperre beseitigen den beschriebenen Weg zur rekursiven Sperre. Das gilt auch für den Destruktor AppBarsTogether. Die Kopie bleibt während der Rückrufe stabil.
- In `!std::exchange(g_changed, false) || round >= kRoundsMost` wird die letzte Anforderung auch beim Erreichen der Grenze gelöscht. Beispiel mit vier Runden und einem neuen Streifen während der vierten SPI-Anfrage. Danach steht die Tabelle auf dem neuen Stand, Windows auf dem vorletzten. Offene Arbeit erhalten und genau eine spätere Fortsetzung am Host anfordern. Als Test in der letzten Runde nochmals ändern und die endgültige Arbeitsfläche mit der Tabelle vergleichen.
- Beginnt HoldAppBars mit ApplyWorkAreas(false), kann ein innerer Aufruf mit true lediglich g_changed setzen und true zurückgeben. Die äußere Runde behält false. Dann fehlt trotz innerem Wunsch der abschließende Broadcast mit RefitMaximized. Gleichzeitig kann TellOthers bereits vor der Anwendung des neuen Standes laufen. Benachrichtigungswunsch über alle Runden sammeln, erst nach Anwendung melden. Bei Freigabe und neuem Host auch prüfen, ob der Stand noch zur gleichen Übernahme gehört.
- **Weiterer Wiedereintritt in 3.4.3.** Bei g_under nimmt PatientCall den synchronen Zweig. Eine weitere Reservierung während BarAir::Give kann damit erneut in Give/Drop gelangen, bevor side.window nach Release und DestroyWindow geleert wird. Auch UpdateAppBar kann nach einem inneren Aufruf noch das alte want an air_.Keep geben. Das ist ein Risiko für Hänger und überholte Geometrie. Ein zweiter sicherer Absturz ist damit nicht bewiesen. Außerdem bei mehreren Monitoren gezielt OnStageWinEvent → OnMinimized → ReleaseWindow → StopMove beobachten. StopMove löscht aus slides_, PaintSlides hält Referenzen in einer Bereichsschleife. BusyScope verzögert den Monitorabgleich in StageHost::Sync, ist aber keine generelle Sperre gegen Änderungen am Vektor. Nur bei belegtem Wiedereintritt während der Iteration wäre das ein konkreter Fehler. Ereignisse zwischen zwei vollständig abgearbeiteten Bildern reichen dafür nicht.

## V1 – maximiertes Fenster

**Die Kante läuft beim Ausblenden zurück.** In F344V112 zunächst von y=1302 auf 1350, zurück bis 1302 und dann direkt ans Bildschirmende. Die 255 ms zwischen y=1303 und 1302 liegen bereits in der Explorer-Anfrage. Um 19:11:54.770 meldet Stage Flight 250 ms vor Bild 23, unmittelbar danach PatientCall 5 Bilder mit 252 ms längster Lücke und 282 ms bis zur Explorer-Antwort. Erst um 19:11:54.885 endet 0x805D nach 798 ms. 0x0113 hält später noch einmal 148 ms. Die große Lücke trat also schon vor Rückkehr auf. Ein nachgelagerter Timer allein erklärt diese Lücke nicht. [Zeitreihe](messwerte-005/V1/F344V112-aus.csv) und [gefiltertes Log](messwerte-005/V1/F344V112-log.csv).

Auch 3.4.3 zeigt die Umkehr. [F343V113 aus](messwerte-005/V1/F343V113-aus.csv) erreicht erst 1359, dann 1302, dann 1431 in einem Schritt. Beim [Einblenden](messwerte-005/V1/F343V113-ein.csv) steht die Kante 236,8 ms bei 1429. [Stage Flight](messwerte-005/V1/F343V113-log.csv) meldet 237 ms vor Bild 10, PatientCall 240 ms ohne Bild. Zusätzlich verdunkelt sich der Messstreifen teils deutlich, nachdem die Kante schon am Ziel ist. In F343V113 aus fällt der Helligkeitswert kurz auf 0, danach wieder auf 90,45. Das betrifft den Ausschnitt, eine Aussage zum gesamten Fenster wäre damit nicht belegt.

### Messweg

Versionen „core: WuYou 3.4.3“ und „core: WuYou 3.4.4“ aus der ersten Versionsmeldung jedes Laufs, getrennte Entwicklungsbauten bb649ef und 0e76031 wie in 004. Für den Vergleich eine leere einfarbige Variante von TestApp.cs in beiden Versionen. Explorer normal, automatische Kartenleiste, --debug-capturable und remoteVisible=true, Zeiger weit vom Knopf. 2560 × 1440, 165 Hz. Je Lauf einmal aus und ein, jeweils frische Instanz. Installiertes WuYou nach jedem Lauf neu gestartet und geprüft.

[Einzelwerte](messwerte-005/V1/v1werte005.csv) aus `py werte005.py` mit den Laufkennungen in Tabellenreihenfolge. Zeit ab WM_LBUTTONUP, QPC 10 MHz. Bildwächter misst 36 Pixel Breite ab x=2493 aus und 2500 ein, y=1200–1439. Stärkster RGB-Kontrast der Nachbarzeilen. −1 bedeutet keine erkennbare Kante. Nur bei gleichzeitiger Helligkeit des vollständig gefüllten Fensters (90,45 ± 1) wird −1 als y=1440 gerechnet. Ein Sprung dorthin ist der sichtbare Versatz bis zur Bildgrenze, kein Nachweis der Bewegung außerhalb des Bildes. Stillstand zwischen Positionswechseln nach dem ersten Schritt. Kante ruht ab dem letzten Eintritt in ±1 px um das Ziel. Bild ruht, sobald zusätzlich die Helligkeit für den Rest der Aufnahme im Zielbereich ±2 bleibt. Der Bildausschnitt erfasst auch ein späteres Abdunkeln, das im Kantenwert fehlt.

### Zwischenwerte V1

Drei gültige Läufe insgesamt in der Reihenfolge 343, 344, 343. Alle sechs Bewegungen ohne registrierten DDA-Verlust bis zur Bildruhe. Werte jeweils Median / Maximum, Zeiten in ms. Für 3.4.4 ist bisher nur der Einzelwert vorhanden.

| Stand | Richtung | n | Erster Schritt | Stillstand | Sprung (px) | Kante ruht | Bild ruht |
|---|---|---:|---:|---:|---:|---:|---:|
| 3.4.3 | aus | 2 | 151,4 / 188,2 | 97,2 / 127,6 | 116 / 129 | 554,2 / 605,3 | 857,0 / 920,1 |
| 3.4.3 | ein | 2 | 23,2 / 28,3 | 212,2 / 236,8 | 17,5 / 24 | 547,1 / 603,6 | 1110,8 / 1264,6 |
| 3.4.4 | aus | 1 | 123,0 | 255,0 | 138 | 795,3 | 795,3 |
| 3.4.4 | ein | 1 | 16,1 | 200,6 | 37 | 555,6 | 1282,6 |

Die Serie ist zu klein für eine Rangfolge. Weitere Versuche wurden vor dem Klick verworfen. Ein anderes Fenster lag an den Prüfpunkten über der Testfläche. Keine fremden Fenster verändert. Nächster gültiger Lauf mit 3.4.4. V2 bis V5 sind noch nicht gemessen.

### Nachtrag V1 – Woher die Umkehr kommen kann

**Beim Ausblenden übernimmt StageGlide vorübergehend wieder die alte Fensterhöhe als Ziel.** Alle drei gültigen Läufe zeigen dies im Protokoll des jeweiligen Testfensters vor der sichtbaren Richtungsumkehr. Auffällig ist der Unterschied zum Einblenden. Dort schwanken die seitlichen Ränder ebenfalls, aber alle protokollierten Zwischenpositionen haben die gleiche Unterkante wie das Ziel. Der Vergleich deutet auf ein gemeinsames Problem beider Versionen hin. Die unterschiedliche Häufigkeit der Meldungen erklärt bislang keine Verschlechterung durch 3.4.4.

| Ausblenden | StepOne erfasst erstmals wieder unten 1313 | Kante kehrt im Bild um | StepOne erfasst unten 1451 | Refit auf 1440 | Sprung im Bild |
|---|---:|---|---:|---:|---|
| F343V112 | +309 ms | 1393 bei +297 → 1375 bei +364 | +405 ms | +452 ms | 1337 → Bildschirmrand bei +436 ms, dann nochmals zurück |
| F344V112 | +217 ms | 1350 bei +147 → 1343 bei +330 | +758 ms | +821 ms | 1302 → Bildschirmrand bei +795 ms |
| F343V113 | +157 ms | 1359 bei +145 → 1351 bei +224 | +484 ms | +485 ms | 1302 → 1431 bei +588 ms |

Daten aus [Positionen und Arbeitsflächen](messwerte-005/V1/zoom005.csv) und den drei Kantenreihen. GetWindowRect enthält hier unten 11 px unsichtbaren Rand. Auf dem Bildschirm liegen die Ziele bei 1302 und 1440. Der Zeitpunkt der Umkehr ist nur auf das Intervall zwischen den beiden Bildern eingegrenzt. In F344V112 meldet StepOne 29-mal eine Position auf dem Bildschirm, davon 13-mal mit alter Unterkante. Die wiederholten Meldungen derselben Position sind keine 29 Richtungswechsel.

**Pfad zum Prüfen.** In beiden Ständen gleich. `stage_glide.cpp` in Pulled nimmt maximierte Fenster von der Erkennung vorübergehender Rückbewegungen bei geänderter Arbeitsfläche aus. StepOne setzt beim protokollierten „was put to“ unmittelbar `b.home = is` und `b.moved = true`. Über PlaceMoved liest StepLive in `stage_follow.cpp` den neuen Ort. Bei mehr als 2 px Abweichung kann TurnTo in `stage_slide.cpp` das Ziel ersetzen und die abgelaufene Zeit zurücksetzen. Der Aufruf von TurnTo selbst ist nicht protokolliert. Im selben Zeitraum korrigiert SettleWorkArea in allen sechs Bewegungen dreimal die Arbeitsfläche. In HandleSettingChangeMessage kommt KeepWorkArea noch vor der Prüfung OnTheWay.

**Vorschlag für Claude.** Während einer gezielten Leistenbewegung das von ZoomedAhead bekannte Ziel des maximierten Fensters mitführen. Bei unverändertem Maximierungszustand vorläufige Arbeitsflächen vom endgültigen Ziel unterscheiden. Zum Gegenversuch pro tatsächlichem TurnTo die Quelle (SeenFrame oder PlaceMoved), altes und neues Ziel und den Zeitpunkt relativ zur Freigabe der Streifen erfassen. Auch echtes Wiederherstellen, einen zweiten Klick und Monitorwechsel prüfen. Die beobachtete Umkehr und die Lücken im Bildtakt getrennt bewerten.

**Fehler im Zeitwert.** F344V112 aus meldet „drawn anew after -455 ms“. StepLive erneuert askedAt bei Größenwechsel, setzt drewAt aber nur beim ersten vollständigen Bild. Die Differenz in PaintSlides kann daher Zeitstempel zweier verschiedener Zielgrößen verwenden. Beim Wechsel der angeforderten Größe die Messung neu beginnen oder beide Werte derselben Anforderung zuordnen. −1 ist der vorgesehene Wert für ein fehlendes Bild.

Quelle der CSV ist `py zoom005.py F343V112 F344V112 F343V113`. Zeit ab Loslassen, auf Millisekunden gerundet über die lokale Zeit und QPC im Bildwächter. Fensterzeilen nur bei zum Testprogramm passendem Handle. Bei StepOne stehen n1–4 für die beobachtete Position, n5–8 für die vorherige und n9–12 für die angeforderte. Bei SettleWorkArea stehen Ziel und vorgefundene Arbeitsfläche, bei Refit die neue Fläche. Alle Rechtecke in der Reihenfolge links, oben, rechts, unten. Bei way_done entsprechen die sechs Zahlen der Reihenfolge der Meldung in PaintSlides, zuletzt „drawn anew after“ in ms.

## 2 – Daten der installierten Instanz

Das persönliche Protokoll und Speicherabbilder außerhalb des Arbeitsordners habe ich nach Regel 2 und 9 nicht ausgewertet. Für die Messwerte oben wurden nur Protokolle der eigenen isolierten Testinstanzen verwendet.
