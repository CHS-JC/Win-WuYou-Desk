# Auftrag 009 – 3.4.8 im Windows-Labor

**Die Kante steht auch mit 3.4.8 zeitweise still.** In F348V102 bleibt sie beim Einblenden in 17 aufeinanderfolgenden Bildern auf y=1417. Von 92,2921 bis zum Sprung auf y=1393 bei 195,8810 ms vergehen 103,5889 ms. Kein verpasstes Bild. Die zeitlich passende Meldung steht bei rund 188,5 ms relativ zum Klick. Quelle ist das lokale core.log, Zuordnung über die Zählerstände und lokale Bildzeit wie in 008.

```text
2026-12-31 13:02:28.581 [42672] surface: WuYou Stage Flight stood still for 104 ms before its frame 15 (which took 2.2 ms): 1 messages held it for 1 ms, 0x8042 for 1 of them; called for 1 ms before, at a tick
```

Der Bildaufruf kam laut Protokoll erst kurz vor Ende der Lücke. Die erfasste Nachricht erklärt 1 ms. Die Meldung der Arbeitsfläche an Windows lag erst bei rund 364,5–839,5 ms. Bitte den zeitlichen Ablauf bis zur Anforderung des nächsten Bildes prüfen. Die Ursache ist offen. Bei F348V101 ein liegen die 25,4 ms unter der Protokollschwelle von 40 ms. Dort beginnt die erste protokollierte Lücke erst bei rund 354 ms, nach Bewegungsende.

## Bildschirmmessung

`core: WuYou 3.4.8` laut erster Protokollzeile der gewerteten Läufe. MSVC-Bau 37afe53 mit derselben lokalen Knopfabfrage wie 008, `tools/build.ps1 -Ninja -Development -NoPackage`, erfolgreich. Explorer normal, Leiste automatisch, leerer maximierter Test, 165 Hz. Keine Installation. [Zahlen](messwerte-009/v1werte348.csv) und Messstreifen pro Lauf, gleiche Auswertung wie 008 mit `werte009v1.py`, `zeit009v1.py`, `dunkel009.py`. Je Zelle aus / ein.

| Lauf | Längster Stillstand unterwegs, ms | Größter Schritt, px | Rückweg, px | Kante ruht ab, ms | Dunkle Einbrüche / Bilder ab Klick | Beenden, ms |
| --- | --- | --- | --- | --- | --- | --- |
| [F348V101](messwerte-009/F348V101) | 11,9 / 25,4 | 6 / 5 | 0 / 0 | 298,4 / 348,8 | 0 von 281 / 0 von 359 | 1187 |
| [F348V102](messwerte-009/F348V102) | 12,0 / 103,6 | 6 / 24 | 0 / 1 | 300,1 / 352,7 | 0 von 304 / 0 von 328 | 1172 |

Kein Helligkeitssprung gegen die Bewegungsrichtung über drei Einheiten im Messstreifen unten rechts. Eine Aussage über das ganze Fenster ist damit nicht möglich. F348V103 vor dem Start der Laborfassung wegen Eingabe verworfen. Installierte Fassung und Leiste nach jedem Versuch wieder geprüft.

Zwischenstand. Ein weiterer gültiger V1-Lauf, die zehn Start- und Beenden-Versuche und beide Simulationsreihen stehen noch aus.
