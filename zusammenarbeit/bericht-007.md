3.4.5 (54cb987) – `tools/build.ps1 -Ninja -Development -NoPackage` bricht ab. In `native/core/ui/stage_glide.cpp:928` verdeckt `last` die gleichnamige lokale Variable aus Zeile 921 (MSVC C4456, als Fehler C2220 behandelt). V1 nicht gemessen.

3.4.6 (9de6a21) – MSVC-Bau erfolgreich, Dateiversion 3.4.6. V1 steht wegen laufender Eingaben noch aus.
