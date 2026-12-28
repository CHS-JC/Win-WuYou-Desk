3.4.5 (54cb987) – `tools/build.ps1 -Ninja -Development -NoPackage` bricht ab. In `native/core/ui/stage_glide.cpp:928` verdeckt `last` die gleichnamige lokale Variable aus Zeile 921 (MSVC C4456, als Fehler C2220 behandelt). V1 nicht gemessen.

| `core: WuYou 3.4.6` · [V1 F346V101](messwerte-007/v1werte346.csv) · 9de6a21 | [aus](messwerte-007/aus346.csv) | [ein](messwerte-007/ein346.csv) | 3.4.3 zum Vergleich |
|---|---|---|---|
| Läuft die Kante zurück? | Nein, 0 px | Nein, 0 px | Ja |
| Wird der Streifen am Ende schwarz? | Nein, Minimum 90,11 | Wieder dunkel für drei Bilder bei 754–766 ms, Helligkeit 14,82 statt 53,42. Ab 772 ms normal. | 5 von 6 Bewegungen mit 3.4.4 zusammen |
| Längster Stillstand der sichtbaren Kante in Bewegung, ms | 12,3 | 24,9 | 97 bis 255 laut Auftrag |
| Kante in Ruhe nach, ms | 296,3 | 348,0 | 490 bis 795 laut Auftrag |
| Windows über die Arbeitsfläche informiert, ms ab Klick | 313–614, nach der Bewegung | 352–747, nach der Bewegung | — |
| Größte Bildlücke [Stage Flight](messwerte-007/log346.csv), ms | 109,5, außerhalb der sichtbaren Bewegung, genaue Lage nicht einzeln protokolliert | 131,0 bei 813–944 ms, nach der Bewegung | — |

```text
2026-12-28 20:42:28.937 [2104] stage: 0000000000051266's way done, 76 frames, 4 of its own, waited 12 ms, 12 ms for the screen, 0 ms for it, drawn anew after 67 ms
2026-12-28 20:42:32.865 [2104] stage: 0000000000051266's way done, 97 frames, 6 of its own, waited 12 ms, 12 ms for the screen, 0 ms for it, drawn anew after 67 ms
```
