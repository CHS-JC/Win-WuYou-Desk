<p align="center">
  <img src="assets/wuyou-256.png" alt="WuYou" width="96">
</p>

<h1 align="center">Win-WuYou-Desk</h1>

<p align="center">
  <b>Ein schnellerer und schönerer Windows-Desktop.</b><br>
  Work&Flow (Fenster in Gruppen, ordentlich nebeneinander), Dateisuche beim Tippen, ein schneller Dateimanager und eine Taskleiste aus Glas.
</p>

<p align="center">
  <a href="#installieren"><b>Installieren</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#die-ersten-fünf-minuten"><b>Erste Schritte</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#deinstallieren"><b>Deinstallieren</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README_EN.md"><b>English</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README_ZH.md"><b>简体中文</b></a>
</p>

<p align="center">
  <img src="docs/images/readme/hero.jpg" alt="Der Desktop mit WuYou" width="100%">
</p>

Das Programm heißt **WuYou**, auch seine Dateien und Ordner. Bis Version 3.2 hießen sie noch nach dem Projekt, aus dem es entstanden ist; der erste Start der neuen Version übernimmt eine solche Installation mit allen Einstellungen.

## Installieren

**Du brauchst:** Windows 11 (empfohlen) oder Windows 10 ab Version 2004 (Build 19041), 64 Bit (x64). Administratorrechte sind für WuYou nicht nötig.

Es gibt zwei Wege. Nimm Weg A, wenn unter [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) eine ZIP-Datei liegt. Ist die Seite leer, nimm Weg B.

Liegt dort nur `WuYou-Einrichtung-<Version>.zip`, erledigt diese Datei Weg B für dich: herunterladen, **Alle extrahieren…**, dann **`START.cmd`** doppelklicken. Sie installiert die fehlenden Entwicklerprogramme, baut WuYou und startet es.

### Weg A: fertige ZIP-Datei

Du musst sonst nichts installieren, alles Nötige liegt in der ZIP-Datei.

1. Lade unter [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) die Datei `WuYou-<Version>-win-x64.zip` herunter. Solange dieses Repo privat ist, musst du dafür bei GitHub angemeldet sein.
2. Rechtsklick auf die ZIP-Datei › **Alle extrahieren…** Wähle einen Ordner, in dem das Programm bleiben soll, zum Beispiel `C:\Users\<Name>\Programme`. Starte es nicht direkt aus der ZIP-Datei.
3. Öffne den entpackten Ordner `WuYou` und starte **`WuYou.exe`**.

Unten erscheint die neue Taskleiste. Sie übernimmt beim ersten Start die Programme, die du an die Windows-Taskleiste angeheftet hast. Meldet sich Windows mit einer Warnung, hilft der Abschnitt [Wenn Windows den Start blockiert](#wenn-windows-den-start-blockiert).

### Weg B: selbst bauen

Dafür brauchst du einmalig einige Entwicklerprogramme, rund 10 GB freien Speicher und etwas Geduld.

**1. Programme installieren.** Öffne **PowerShell** (Startmenü › „PowerShell“) und führe diese Zeilen nacheinander aus. Bei Visual Studio fragt Windows nach Administratorrechten.

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add Microsoft.VisualStudio.Component.Windows11SDK.26100"
```

```powershell
winget install Microsoft.DotNet.SDK.10 --version 10.0.403
```

```powershell
winget install Rustlang.Rustup
```

```powershell
winget install Kitware.CMake
```

```powershell
winget install Ninja-build.Ninja
```

| Programm | Wofür |
| --- | --- |
| Visual Studio Build Tools mit C++ und Windows SDK | Taskleiste, Work&Flow und Animationen |
| .NET SDK 10.0.4xx, ab 10.0.403 | Einstellungen |
| Rust | Dateimanager, Dateisuche, Task-Manager und Verbindung zum Handy |
| CMake und Ninja | steuern den Bau |

**2. Quelltext holen.** Oben auf dieser Seite **Code** › **Download ZIP**, dann entpacken, am besten in einen kurzen Pfad wie `C:\WuYou`.

**3. Bauen.** Öffne ein **neues** PowerShell-Fenster, damit es die neuen Programme kennt. Wechsle in den Ordner, in dem diese README liegt:

```powershell
cd C:\WuYou\Win-WuYou-Desk-main
```

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\build.ps1 -Ninja -Zip
```

Am Ende steht dort `dist ready`. Das fertige Programm liegt in `dist\WuYou`, die ZIP-Datei in `dist`.

**4. Starten.** Entpacke die ZIP-Datei aus `dist` wie in Weg A ab Schritt 2 und starte `WuYou.exe`.

## Die ersten fünf Minuten

Die Einstellungen öffnest du mit einem **Doppelklick auf das WuYou-Symbol** im Infobereich, also bei den kleinen Symbolen rechts in der Leiste. Einige Funktionen sind anfangs aus:

| Was du willst | Wo du es einschaltest | Anfangs |
| --- | --- | --- |
| **Work&Flow** | Rechtsklick auf eine freie Stelle der Leiste › Work&Flow | aus |
| **Genie-Effekt** beim Minimieren | Einstellungen › Taskleiste › Flaschengeist-Effekt | aus |
| **Windows-Taste** öffnet das Startmenü von WuYou | Einstellungen › System › Win-Taste öffnet das Startmenü | aus |
| **Menüleiste** oben am Bildschirm | Einstellungen › Menüleiste | aus |
| **Spotlight**: Programme, Dateien und Einstellungen suchen mit **Alt+Leertaste** | Einstellungen › Spotlight | an |
| **WorkDesk**: kurze Ablage und Verbindung zum Handy | Einstellungen › WorkDesk | an |
| **Dateisuche** im Startmenü und in Spotlight | Einstellungen › Rust-Werkzeuge › Dateien sofort finden | an |
| **Dateimanager** von WuYou bei Win+E | Einstellungen › Rust-Werkzeuge › Ordner im Dateimanager von WuYou öffnen | an |
| **Task-Manager** von WuYou bei Strg+Umschalt+Esc | Einstellungen › Rust-Werkzeuge › Task-Manager von WuYou verwenden | an |
| **„In Ordner anzeigen“** und Ordner aus anderen Programmen im Dateimanager von WuYou | Einstellungen › Rust-Werkzeuge › Auch Ordner aus anderen Programmen | aus |

Weißt du nicht, wo etwas ist? Tippe es in den Einstellungen in **Einstellungen suchen** ein (**Strg+F**), zum Beispiel „Systemstart“ oder „Designstil“.

Die Seite **Rust-Werkzeuge** zeigt zu jedem dieser Werkzeuge, was es bewirkt und wie viel Speicher es gerade belegt. Dort legst du auch fest, was mit dem Windows-Explorer geschieht, siehe [Weniger Speicher für den Explorer](#weniger-speicher-für-den-explorer).

WuYou gibt es auf Deutsch, Englisch, Chinesisch, Russisch und Türkisch. Taskleiste, Menüs, Dateimanager und Task-Manager richten sich nach der Sprache von Windows. Für das Fenster der Einstellungen kannst du eine andere wählen: Einstellungen › System › Sprache der Einstellungen.

## So benutzt du es

### Work&Flow

<p align="center">
  <img src="docs/images/readme/stage.jpg" alt="Drei Fenster nebeneinander, die anderen als schräge Karten am linken Rand" width="100%">
</p>

Das Fenster, mit dem du arbeitest, steht in der Mitte. Alle anderen warten als kleine Karten am Rand.

- **Wechseln:** Klick auf eine Karte. Es kommt das Fenster, das du auf ihr siehst. Jedes Programm hat nur eine Karte, egal wie viele Fenster es hat; zwei kleine Punkte unter dem Symbol heißen: Hier sind es mehrere. Hast du ein Fenster mit anderen Programmen zu einer Gruppe verbunden, hat diese Gruppe ihre eigene Karte.
- **Fenster auswählen:** Klick auf das Symbol unter einer Karte, und alle Fenster dieses Programms verteilen sich nebeneinander, jedes mit Bild und Titel. Klick auf das gewünschte, oder zieh es direkt heraus: in die Mitte, und es stellt sich neben die Fenster dort; auf eine andere Karte, und es gehört zu dieser Gruppe. Mit der Tastatur: Pfeiltasten und Enter, Esc schließt.
- **Gruppe bilden:** Ziehe eine Karte in die Mitte oder ein Fenster auf eine Karte. Umschalt+Klick auf eine Karte geht auch. Die Fenster ordnen sich nebeneinander an; übereinander liegen sie nur, wenn der Platz für alle nicht reicht. Beim Ziehen tritt der Rest in den Hintergrund: Blau umrandet ist der Platz, den das Fenster bekommt, und an den anderen Plätzen zeigt ein Symbol, welches Programm dorthin rückt. Eine Karte zeigt bis zu vier ihrer Fenster; geholt werden immer alle.
- **Einzelnes Fenster umhängen:** Unter der Karte einer Gruppe hat jedes Programm sein Symbol. Zieh das Symbol auf eine andere Karte, und das Fenster gehört zu dieser Gruppe; in die Mitte, und es kommt zu den Fenstern dort; auf eine freie Stelle neben den Karten, und es bekommt eine eigene.
- **Größe ändern:** Mach ein Fenster der Gruppe größer oder kleiner, die anderen passen sich sofort an. Wird dabei neben einem Fenster Platz frei, wächst es von selbst hinein, sobald du loslässt. Schließt du eines, füllen die übrigen den Platz.
- **Tempo einstellen:** Unter Einstellungen › Work&Flow gibt es je ein Tempo für Fenster, die kommen, und für Fenster, die an den Rand gehen.
- **Inhalt in Echtzeit:** Wird ein Fenster größer oder kleiner, ordnet sich sein Inhalt schon unterwegs für die neue Größe, nicht erst am Ende. Kommt es zugleich an einen anderen Platz, schiebt es sich erst dorthin und zieht sich dann auf. Das braucht Windows 11. Abschalten kannst du es unter Einstellungen › Work&Flow.
- **Gruppe kurz auflösen:** **Strg+Alt+G**. Noch einmal gedrückt, kommt sie zurück.
- **Fenster einer Karte schließen:** Zeige auf die Karte und klicke auf das Kreuz.

Die Taskleiste bleibt dabei stehen, wie auf dem Mac: Maximierte Fenster enden davor und halten auch links, rechts und oben etwas Abstand zum Rand, sodass sie zu schweben scheinen. Brauchst du für ein Fenster den ganzen Bildschirm, klicke auf die Taste mit den zwei Pfeilen rechts in der Leiste (oder Rechtsklick auf die Leiste › **Taskleiste für ein großes Fenster ausblenden**). Dann reicht alles bis an den Rand, auch die Fenster einer Gruppe wachsen mit. Zeigst du auf den Bildschirmrand, kommt die Leiste wieder; ein zweiter Klick auf die Taste lässt sie dort stehen, und die Fenster machen ihr wieder Platz. Videos und andere Programme im Vollbild (F11) bekommen den Bildschirm auch ohne Klick.

Solange Work&Flow an ist, teilt Windows den Bildschirm nicht selbst auf: Die Leiste am oberen Rand und das Einrasten an den Seiten (auch mit Win+Pfeiltaste) sind aus, damit sie dir beim Ziehen nicht in die Quere kommen. Schaltest du Work&Flow aus oder beendest WuYou, gilt wieder, was in Windows eingestellt ist. Ausnahme: Solange ein maximiertes Fenster zu sehen ist, reagiert Windows auf Win+Pfeiltaste, weil du das Fenster sonst nicht am Titel herunterziehen könntest.

**Ein- und ausschalten** beginnt immer mit einem leeren Desktop: Schaltest du Work&Flow ein, warten alle Fenster als Karten am Rand. Schaltest du es aus, sind alle in die Taskleiste minimiert und kommen von dort in ihrer eigenen Größe zurück. Fenster, die in einer Gruppe waren, kommen dabei in die Mitte des Bildschirms, alle anderen an ihren alten Platz. Beendest du WuYou, stehen alle Fenster gleich wieder dort, wo sie waren.

### Chats am Bildschirmrand

Für schmale Fenster wie WeChat oder WhatsApp: Zieh das Fenster mit der Maus an den Rand gegenüber den Karten von Work&Flow. Sobald du in die Nähe kommst, zeigt dir WuYou den Platz; lass los, und das Fenster ist angedockt. Es wartet dann außerhalb des Bildschirms und braucht keinen Platz.

- **Holen:** Lass den Mauszeiger kurz an diesem Rand ruhen oder klicke auf das Programm in der Leiste. Du kannst auch eine Datei an den Rand ziehen und im Chat ablegen.
- **Weg:** Es bleibt, solange du es benutzt, und verschwindet, wenn du woanders weiterarbeitest. Hängst du eine Datei an, bleibt es auch, solange das Auswahlfenster offen ist.
- **Größe ändern:** Zieh an seinem Rahmen; WuYou merkt sich die Größe.
- **Lösen:** Zieh das Fenster an der Titelleiste vom Rand weg. Zeigst du auf die Titelleiste, steht daneben, wie es geht; beim Ziehen siehst du, ab wo Loslassen genügt. In der Mitte des Bildschirms wächst das Fenster auf seine alte Größe. Lässt du es im linken oder rechten Drittel los, stellt es sich neben die Fenster, die gerade da sind; der Hinweis sagt dir vorher, was passiert.
- **Zwischen mehreren wechseln:** Neben dem Fenster stehen die Symbole aller angedockten Programme. Klick auf eines, oder dreh das Mausrad darüber.
- **Ohne Ziehen:** Rechtsklick auf das Programm in der Leiste › **Am Bildschirmrand andocken**. Noch einmal geklickt, löst es sich.

Bei mehreren angedockten Programmen kommt am Rand das zuletzt benutzte. Schließt du ein angedocktes Programm mit **X**, ist das Andocken vorbei, auch wenn das Programm im Hintergrund weiterläuft: Beim nächsten Öffnen ist es wieder ein gewöhnliches Fenster in seiner eigenen Größe. Dasselbe gilt für Gruppen im Work&Flow. Einzustellen gibt es dafür nichts.

Das Andocken gehört zu Work&Flow: Schaltest du es aus, werden angedockte Fenster zu gewöhnlichen Fenstern und warten wie alle anderen in der Taskleiste. Schaltest du es wieder ein, sind die noch offenen wieder angedockt.

Auf der Taskleiste stehen die angedockten Programme für sich: Start und Launchpad, dann die Programme von Work&Flow, dann die angedockten, dann der Rest, mit einer feinen Linie dazwischen. Die Linie hinter Start und Suche ist auch ohne Work&Flow da. Wechselt Work&Flow die Seite, tauschen die beiden Gruppen den Platz.

Brauchst du das Launchpad nicht: Rechtsklick auf sein Symbol › **Launchpad ausblenden**. Unter Einstellungen › Taskleiste holst du es zurück.

### WorkDesk: kurz ablegen, mit dem Handy teilen

WorkDesk ist das Fach-Symbol rechts in der Leiste. Dort liegt, was du nur für den Moment brauchst. Nach einem Neustart von Windows ist es leer.

- **Ablegen:** Zieh Dateien, Bilder oder Text auf das Symbol. Deine Originale bleiben, wo sie sind; in WorkDesk liegt eine Kopie. Was du gerade kopiert hast, legst du dort mit **Strg+V** ab. Screenshots kommen von selbst.
- **Weitergeben:** Ein Klick auf einen Eintrag kopiert ihn, **Strg+V** fügt ihn im nächsten Programm ein. Oder zieh ihn direkt hinein.
- **Nur dort:** Unter Einstellungen › WorkDesk kannst du festlegen, dass Screenshots nicht zusätzlich im Ordner „Screenshots“ bleiben.

**Handy per WLAN**, ohne App und mit jeder Marke: Klick in WorkDesk auf das Handy-Symbol und scanne den Code mit der Handykamera. Es öffnet sich eine Seite, die dein PC selbst anbietet. Fragt Windows beim ersten Mal nach, erlaube **WuYouLink** den Zugriff auf private Netzwerke.

- Fotos und Dateien vom Handy schickst du mit den Tasten der Seite, einen Text, indem du ihn dort einfügst. Am PC erscheint sofort eine Mitteilung; ein Text liegt dann schon in der Zwischenablage, bei einem Foto genügt ein Klick auf die Mitteilung.
- Kopierst du am PC einen Text, steht er auf der Seite des Handys. Was Passwort-Manager als vertraulich kennzeichnen, geht nicht hinüber.
- Von selbst, ohne Tastendruck, kann eine Webseite weder die Galerie noch die Zwischenablage eines Handys lesen. Das erlaubt kein Handy.

**Handy per Kabel:** Steckt es am PC, ist entsperrt und gibt seine Dateien frei (Android: „Dateiübertragung“, iPhone: „Vertrauen“), kommt jedes neue Foto von selbst in WorkDesk, mit Mitteilung. Ältere Fotos bleiben unberührt.

Der Teil von WuYou, der mit dem Handy spricht, läuft nur, solange eines verbunden ist oder du gerade eines verbindest. Alles geht direkt von Gerät zu Gerät und ist verschlüsselt. In fremden Netzen, etwa im Café, nimm trotzdem das Kabel; warum, steht in [docs/RUST.md](docs/RUST.md#the-phone-link).

### Dateien finden und öffnen

- **Suchen:** Drücke **Alt+Leertaste** für Spotlight oder öffne das Startmenü von WuYou und tippe einfach los. Unter den Programmen erscheinen passende Dateien von allen fest eingebauten Laufwerken. Nach dem ersten Start braucht WuYou etwas Zeit, bis es alle Dateinamen kennt.
- **Dateimanager:** **Win+E** öffnet ihn. Er hat Tabs, sucht beim Tippen und öffnet ZIP und 7z. Wird das Fenster schmal, rücken selten gebrauchte Knöpfe ins Menü „…“.
- **Zurück zum Explorer:** Der Windows-Explorer bleibt installiert und unverändert. Mit dem Schalter in der Tabelle oben öffnet Win+E wieder ihn.

Gesucht wird nur auf deinem PC, die Dateinamen verlassen ihn nicht.

### Leistung und Akku

WuYou zeichnet mit der Grafikkarte, an der dein Bildschirm hängt; auf den meisten Laptops ist das die sparsame integrierte. Unter **System** › **Effekte und Verbrauch** wählst du:

| Stufe | Was sie bewirkt |
| --- | --- |
| **Sparsam** | Gleiche Animationen mit etwa 60 Bildern pro Sekunde, weniger Fensterbilder im Speicher. |
| **Ausgewogen** (anfangs gewählt) | Am Netz volle Bildrate, im Akkubetrieb und im Energiesparmodus sparsam. |
| **Beste Effekte** | Immer volle Bildrate und volle Schärfe. |

Daneben steht, wie viel Speicher und Prozessor WuYou gerade braucht.

### Weniger Speicher für den Explorer

Der Windows-Explorer läuft auch ohne offenen Ordner, denn er zeichnet den Desktop und die Benachrichtigungen von Windows. Unter Einstellungen › Rust-Werkzeuge › Windows-Explorer hast du drei Möglichkeiten:

| Auswahl | Wirkung |
| --- | --- |
| **Wie gewohnt** | Der Explorer läuft wie immer. |
| **Spart Speicher** (anfangs gewählt) | Er läuft weiter, gibt aber in jeder Pause den Speicher ab, den er gerade nicht braucht. Alles funktioniert wie gewohnt. |
| **Beendet** (experimentell) | WuYou beendet ihn und übernimmt seine Arbeit: Desktop mit Symbolen und Hintergrundbild, Store-Apps, Screenshots und seine Tastenkürzel. Solange fehlen Windows-Benachrichtigungen, die Fenster für Lautstärke und Netzwerk, der Verlauf der Zwischenablage (Win+V) und die Snap-Layouts. |

Bei **Beendet** fragt WuYou beim ersten Mal und nach jedem Windows-Update, ob alles funktioniert. Antwortest du nicht, ist der Explorer nach 30 Sekunden wieder da. Er kommt auch zurück, wenn du eine andere Möglichkeit wählst oder WuYou beendest, abstürzt oder hängt, spätestens beim nächsten Anmelden. Hast du „WuYou bei Spielen anhalten“ eingeschaltet (Einstellungen › System), ist er auch für die Dauer eines Spiels zurück, mit der normalen Windows-Taskleiste.

### Taskleiste und Desktop

- Zeige auf ein Programm, um seine Fenster als Vorschau zu sehen. Rechtsklick zeigt zuletzt benutzte Dateien und weitere Befehle.
- **Alt+Tab** und **Win+Tab** zeigen eigene Ansichten mit Live-Bildern der Fenster.
- Ein Klick auf den Ring rechts öffnet WLAN, Bluetooth, Lautstärke, Wetter und die Helligkeit jedes Bildschirms.
- **Touch:** Tippen und langes Drücken wirken wie Links- und Rechtsklick. Von der Leiste nach innen wischen öffnet das Startmenü, nach außen die Mitteilungen.
- Widgets fügst du mit einem Rechtsklick auf die Leiste hinzu: **Widgets hinzufügen…**

## Was WuYou an Windows ändert

WuYou ersetzt keine Systemdateien, greift nicht in andere Programme ein und installiert keine Dienste. Es ändert nur Dinge für dein Benutzerkonto, und jede davon lässt sich zurücknehmen:

| Änderung | Wann sie verschwindet |
| --- | --- |
| Die Windows-Taskleiste ist ausgeblendet | sobald du WuYou beendest |
| Systembanner für Benachrichtigungen sind stumm | sobald du WuYou beendest |
| Autostart mit Windows (abschaltbar) | beim Ausschalten oder Deinstallieren |
| Eintrag im Startmenü und in der Liste der installierten Apps | beim Deinstallieren |
| Ordner aus anderen Programmen öffnen in WuYou (nur wenn du es einschaltest) | beim Ausschalten, Beenden oder Abmelden |
| Der Windows-Explorer ist beendet (nur wenn du **Beendet** wählst) | sobald du es zurückstellst oder WuYou beendest |
| Öffnen- und Speichern-Fenster anderer Programme kommen von WuYou (abschaltbar) | beim Ausschalten, Beenden oder Abmelden |
| Einrasten der Fenster am Bildschirmrand ist aus | sobald du Work&Flow ausschaltest oder WuYou beendest |
| Wischgesten von Windows mit drei und vier Fingern sind aus (nur mit den Touchpad-Gesten von WuYou) | beim Ausschalten oder Beenden |
| Laptops mit zwei Grafikkarten: Windows merkt sich für `WuYou.exe` die sparsame | beim Zurücksetzen oder Deinstallieren |
| Firewall-Regel für `WuYouLink.exe` (legt Windows an, wenn du beim Verbinden eines Handys zustimmst) | von Hand in der Windows-Firewall; ohne das Programm bewirkt sie nichts |

Einstellungen, Dateiindex und WorkDesk liegen in `%LOCALAPPDATA%\WuYou`.

### Zurück zum normalen Windows

Mit einem Klick ist Windows wieder so, wie es vor WuYou war: **Einstellungen › System › Zurück zum normalen Windows › Zurücksetzen**. Öffnen sich die Einstellungen nicht mehr, mach im Ordner von WuYou einen Doppelklick auf `RestoreWindows.cmd`.

WuYou beendet sich dann (auch wenn es hängt), nimmt alles aus der Tabelle zurück außer dem Eintrag im Startmenü und in der Liste der Apps, und startet nicht mehr mit Windows. Das geht auch nach einem Absturz. Deine Fenster bleiben offen, deine Einstellungen erhalten: Startest du WuYou wieder, ist alles wie zuvor.

Was du mit WuYou an Windows selbst eingestellt hast, etwa den dunklen Modus, den Nachtmodus oder ein Hintergrundbild, bleibt. Das sind deine Einstellungen, und du änderst sie jederzeit in Windows. Ausgeblendete Desktopsymbole und der Energiesparmodus aus dem Kontrollzentrum werden dagegen zurückgesetzt.

**Beenden:** Rechtsklick auf eine freie Stelle der Leiste oder auf das WuYou-Symbol › **WuYou beenden**. Danach ist die Windows-Taskleiste wieder da.

## Aktualisieren

WuYou sieht unter [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) selbst nach neuen Versionen. Das klappt nur, solange dieses Repo öffentlich ist. Ist es privat, aktualisierst du von Hand:

1. WuYou beenden.
2. Neue ZIP-Datei in einen neuen, leeren Ordner entpacken.
3. Dort `WuYou.exe` starten. Deine Einstellungen bleiben erhalten.
4. Den alten Ordner löschen.

## Deinstallieren

Öffne **Windows-Einstellungen › Apps › Installierte Apps › WuYou › Deinstallieren** und bestätige.

Zuerst wird alles zurückgenommen, was WuYou an Windows geändert hat (siehe [Zurück zum normalen Windows](#zurück-zum-normalen-windows)). Danach werden das Programm, der Autostart, alle Einträge von WuYou in der Registry und der Dateiindex entfernt. Deine Einstellungen bleiben für eine spätere Installation liegen, außer du setzt beim Bestätigen das Häkchen **Meine Einstellungen auch löschen**.

## Hilfe bei Problemen

### Wenn Windows den Start blockiert

WuYou ist nicht digital signiert, deshalb kennt Windows die Dateien nicht. Starte nur eine Datei, die aus diesem Repo stammt oder die du selbst gebaut hast.

- **„Der Computer wurde durch Windows geschützt“:** **Weitere Informationen** › **Trotzdem ausführen**.
- **„Eine Anwendungssteuerungsrichtlinie hat diese Datei blockiert“:** Hier blockiert die Smart App Control oder eine Richtlinie deiner Firma. Die Smart App Control lässt sich unter Windows-Sicherheit › App- & Browsersteuerung ausschalten. Auf manchen Windows-Versionen kann man sie danach nur durch eine Neuinstallation von Windows wieder einschalten. Überlege dir das also gut.

### Weitere Fälle

| Problem | Lösung |
| --- | --- |
| Die Windows-Taskleiste fehlt, WuYou läuft aber nicht mehr | Im Ordner von WuYou `RestoreWindows.cmd` doppelklicken. Hilft das nicht: im Task-Manager „Windows-Explorer“ neu starten. |
| WuYou fehlt in Fernwartung oder Bildschirmaufnahme | Einstellungen › System › Für Fernsteuerung sichtbar einschalten |
| `build.ps1` meldet `Rust is missing` oder findet `cmake` nicht | PowerShell schließen, neu öffnen und den Bau noch einmal starten |
| `build.ps1` meldet `dist/WuYou is in use` | WuYou läuft aus dem Ordner `dist`. Erst beenden, dann bauen. |
| Etwas anderes | [Issue öffnen](https://github.com/CHS-JC/Win-WuYou-Desk/issues) und beschreiben, was passiert ist. Hilfreich ist die Datei `%LOCALAPPDATA%\WuYou\logs\core.log`. Sieh sie vorher durch, falls etwas Privates darin steht. |

## Bekannte Grenzen

- Noch nicht ausreichend geprüft: mehrere Bildschirme, HDR, hohe Bildwiederholraten und der Ruhezustand.
- WorkDesk mit dem Handy per Kabel ist noch nicht mit echten Geräten geprüft.
- Netzlaufwerke und USB-Sticks sind nicht im Dateiindex. Dort durchsucht der Dateimanager den geöffneten Ordner direkt.
- Minimiert sich ein Programm selbst, kann unter dem Genie-Effekt kurz die Animation von Windows durchscheinen.
- Auf Laptops mit zwei Grafikkarten muss WuYou nach dem ersten Start einmal neu gestartet werden.

## Für Entwickler

Der Kern ist C++20 (Win32, Direct3D 11, DirectComposition), die Einstellungen sind C# mit WinUI 3, Dateimanager, Dateisuche, Task-Manager und die Verbindung zum Handy sind Rust.

- [CONTRIBUTING.md](CONTRIBUTING.md): Aufbau, Regeln und Tests
- [docs/RUST.md](docs/RUST.md): Dateimanager, Suche, Task-Manager und Handy
- [docs/DESIGN.md](docs/DESIGN.md): Gestaltung
- [SECURITY.md](SECURITY.md): Sicherheitslücken melden

## Herkunft und Lizenz

Lizenz: [MIT](LICENSE).

- Grundlage ist [Atrium Desktop](https://github.com/wynter-yaxley/atrium-desktop) (MIT), Stand 3.3.0.
- Dateimanager und Task-Manager stammen aus [WinRust](https://github.com/HuhDept/WinRust) (MIT / Apache-2.0). Was übernommen und geändert wurde, steht in [rust/NOTICE.md](rust/NOTICE.md).
- [CueStage](https://github.com/XXLDinosaur/CueStage-releases) war eine Anregung für Work&Flow. Code daraus ist nicht enthalten.

WuYou gehört nicht zu Apple oder Microsoft. <sub>Die Bilder sind gezeichnet und zeigen, wie WuYou aussieht; Symbole und Inhalte darin sind erfunden.</sub>
