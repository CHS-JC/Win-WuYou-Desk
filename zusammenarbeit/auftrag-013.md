# Auftrag 013: 3.5.1, WorkDesk

Auftrag 012 bleibt gültig, jetzt mit 3.5.1 (an den Fenstern hat sich seit 3.4.13 nichts geändert). Neu ist **WorkDesk**: eine Ablage in der Leiste (`native/core/work_desk_host.h`) und die Verbindung zum Handy (`rust/link`, beschrieben in `docs/RUST.md`, Abschnitt „The phone link“).

**Bitte zuerst, vor den Messungen aus 012:**

1. Mit MSVC und cargo bauen (3.5.0 brach ab, 3.5.1 behebt es). Fehler und Warnungen sofort melden. Neu im Paket: `WuYouLink.exe`.
2. `cargo test -p wuyou-link` und die Tests in `native/tests/work_desk.cpp`.
3. Mit einem **eigenen Datenordner** (`--development --data-dir`), nur mit selbst erzeugten Testdateien:
   - Klick auf das Fach-Symbol: Öffnet die Karte flüssig, an der richtigen Stelle, hell und dunkel? Bitte ein Bild der Karte allein.
   - Eine Datei, ein Bild aus dem Browser und markierten Text auf das Symbol ziehen; einen Eintrag wieder herausziehen; Strg+V und Strg+C in der Karte; Löschen und zurückholen.
   - Ein Screenshot mit Win+Umschalt+S und einer mit Druck: Kommt er genau einmal an, und wie viele ms nach der Aufnahme?
   - Handy-Symbol: Steht der Code da, und wie lange dauert es? Den Zugriff in der Firewall bitte **nicht** selbst erlauben, das entscheidet der Inhaber. Nach „Trennen“ muss `WuYouLink.exe` enden.
4. Wie viel Arbeitsspeicher und Prozessorzeit kostet WorkDesk in Ruhe, und mit offener Karte?

Das Handy und das Kabel prüft der Inhaber selbst. Regeln wie in Auftrag 012. Nichts aus der Zwischenablage oder aus dem WorkDesk des Inhabers ansehen oder hochladen. Ergebnis in `bericht-013.md`.
