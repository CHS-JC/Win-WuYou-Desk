# Alltagsfälle: Was mit Fenstern passiert, und wie es geprüft ist

Diese Liste geht die Situationen durch, die mit Work&Flow und angedockten Fenstern im Alltag vorkommen. Für jede steht hier, was der Benutzer sehen soll und wie der Fall geprüft ist.

Wie geprüft wurde:

- **S** – in einer Simulation: der echte Work&Flow mit echten Fenstern eines anderen Programms unter Wine. Alle paar Millisekunden wird festgehalten, was der Benutzer von jedem Fenster sähe. Ein Fall besteht, wenn nie nichts zu sehen ist, das Fenster nicht springt und am Ende am richtigen Platz steht. Grafikkarte, Bildschirmaufnahme und die Vorschaubilder sind dabei nachgestellt.
- **T** – ein Test in `native/tests`.
- **C** – am Code durchgegangen, nicht ausgeführt.

Die Simulation ersetzt keinen echten Windows-Rechner. Was sie nicht zeigen kann: wie schnell eine bestimmte Grafikkarte das erste Bild liefert und wie sich ein bestimmtes Programm (WeChat, Chrome, Word) genau verhält.

## Ein Fenster

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Maximieren und wiederherstellen (Knopf, Doppelklick auf die Titelleiste) | Das Fenster wächst oder schrumpft fließend. Es bekommt seine neue Größe nur einmal, schon am Anfang und unsichtbar; sein neues Aussehen blendet unterwegs ein | S |
| Maximieren und sofort wieder zurück, auch fünfmal schnell hintereinander | Es kehrt um, wo es gerade ist. Ist es eben erst angekommen, wartet es höchstens 160 ms auf sein Bild und schrumpft dann genauso fließend | S |
| Taskleiste aus oder ein bei einem maximierten Fenster, und Windows braucht 0,6 s, bis es die neue Fläche angenommen hat | Das Fenster geht sofort mit der Leiste mit und ist nach 0,34 s da; das Warten ist nicht zu sehen. Vorher stand es so lange still und sprang dann | S |
| Maximieren, wenn die Kartenleiste immer zu sehen ist | Es wächst bis neben die Leiste, nicht erst darunter und dann zurück | S, C |
| Ein Programm öffnet ein kleines Fenster über seiner Arbeit: Löschen, Entpacken, Kopieren, Rückfrage | Das eigentliche Fenster bleibt, wie und wo es ist, auch maximiert; das kleine liegt darüber und geht wieder | S, T |
| Kleine Dateien löschen oder entpacken im WuYou-Explorer (unter 0,6 s) | Gar kein Fortschrittsfenster | C |
| Win+Pfeil hoch, runter (Explorer beendet) | Dieselbe Bewegung wie mit dem Knopf | S |
| Win+Pfeil links, rechts (Explorer beendet), auch aus dem maximierten Zustand und schnell hintereinander | Das Fenster gleitet in die halbe Bildschirmbreite; ein zweiter Druck lenkt es unterwegs um | S |
| Store-Apps (Armoury Crate, Windows-Einstellungen) maximieren und wiederherstellen | Wie jedes andere Fenster. Der Klick kommt bei ihnen nicht an, solange das Fenster unter seinem Bild unsichtbar ist; WuYou sagt ihnen dann direkt, was gewünscht ist | S |
| Dasselbe bei einem Programm, das gerade beschäftigt ist | Das Bild wächst, der Klick wird nicht doppelt ausgeführt | S |
| Am Rand eines maximierten Fensters ziehen (Programme mit eigener Titelleiste, z. B. Claude) | Das Fenster geht sofort mit der Maus mit, nicht erst beim Loslassen. Nur angeklickt, bleibt es maximiert; mit Esc wird es wieder maximiert | S; Esc: C |
| Mit der Maus an der Titelleiste ziehen, auch aus dem maximierten Zustand | Es hängt am Mauszeiger, Windows bewegt es selbst. WuYou ordnet erst wieder, wenn du loslässt; wartende Fenster der Gruppe kommen dann zurück | C |
| Minimieren | Das Bild fliegt vom Platz des Fensters in die Kartenleiste; das Fenster geht erst, wenn das Bild zu sehen ist | S |
| Minimieren, während sich im Fenster gerade etwas geändert hat (Werkzeugleiste eines PDFs, Knopf unter dem Zeiger), auch viele Male hintereinander | Was wegfliegt, ist genau das, was das Fenster in diesem Moment zeigt; Karte und Rückweg zeigen dasselbe. Nichts blitzt auf. War der Klick schneller als die Aufnahme, legt sich das letzte Bild weich darüber | S |
| Minimieren und zurückholen, maximiert oder nicht | Um das Fenster herum wird es nicht kurz dunkler: Bild und Fenster haben zusammen nie mehr Schatten, als das Fenster allein hat. Das Bild geht erst weg, wenn das Fenster darunter wieder ganz da ist | S, T |
| Minimieren, während es noch wächst | Es fliegt von dort weiter, wo es gerade ist, und kommt später an seinen richtigen Platz zurück | S |
| Ein Programm öffnet selbst ein weiteres Fenster, klein oder groß (Bild aus WeChat, zweiter Ordner, zweites Dokument) | Es legt sich über das, was da ist. Alle anderen Fenster bleiben, wo und wie groß sie sind, auch ein maximiertes; schließen, minimieren und vergrößern ändert daran nichts | S, T |
| Dasselbe, und die Taskleiste geht oder kommt | Das maximierte Fenster darunter wächst oder schrumpft fließend; das obere ist dabei immer zu sehen | S |
| Dasselbe aus einem angedockten Fenster | Das angedockte bleibt da, solange du an ihm oder an dem neuen Fenster bist, und die Bühne bleibt, wie sie ist. Das neue liegt darüber; klickst du das angedockte an, ist dieses vorn | S |
| Ein Hilfsprogramm desselben Herstellers öffnet das Fenster (Mini-Programme von WeChat) | Wie ein Fenster des Programms selbst. Ein Link öffnet dagegen den Browser als eigenes Programm mit eigener Karte | T |
| Andere Karte und zurück | Beide Fenster gehen auf dieselbe Karte und kommen genauso übereinander zurück | S |
| Du ziehst das Fenster selbst aus der Leiste neben ein anderes | Dann stehen sie nebeneinander, wie bei jedem Fenster | C |
| Zwei Fenster desselben Programms (zwei VS Code) | Sie teilen sich eine Karte, denn jedes Programm steht nur einmal in der Leiste. Kommt eines nach vorn, während das andere auf der Bühne steht, liegt es darüber | S, T |
| Eigene Knöpfe des Programms (WeChat, Electron) | Wie mit den Knöpfen von Windows. War es ein anderer Knopf und nichts ändert sich, bleibt das Fenster stehen | S |
| Eine andere Karte oder der Desktop, während es noch wächst | Es fliegt von dort in die Leiste; beim Zurückholen ist es so groß, wie es werden sollte | S |
| Dasselbe, und gleich wieder zurück, bevor es minimiert ist | Sein Bild kehrt um und fliegt an seinen Platz | S |

## Gruppen

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Eines von zweien maximieren | Es wächst, das andere fliegt gleichzeitig in die Leiste | S |
| Wiederherstellen | Es schrumpft an seinen Platz, das andere kommt gleichzeitig zurück | S |
| Eines schließen, minimieren oder dazuholen | Die übrigen füllen den Platz oder machen Platz, ohne sich zu überlappen | S |
| Eine Karte auf die Bühne ziehen, während dort schon eine Gruppe steht | Die Gruppe bleibt, das neue Fenster kommt dazu; auch wenn unterwegs kurz der Desktop nach vorn kommt | S, T |
| Ein Nachbar kommt dabei an einen anderen Platz und wird größer (das obere Fenster geht, WeChat rückt nach oben) | Er schiebt sich erst in seiner Größe dorthin und zieht sich dann auf. Wird er kleiner, zieht er sich erst zusammen und schiebt sich dann. Beides geht ohne Halt ineinander über, und alle Fenster der Gruppe halten sich daran | S, T |
| Rechts steht ein Fenster, das links daneben geht oder kommt dazu (Browser und Dateimanager) | Sein rechter Rand bleibt stehen, es öffnet sich nach links oder zieht sich nach rechts zusammen. Was rechts in ihm steht, bleibt dabei stehen | S, T |
| Ein geschlossenes wieder öffnen, auch eines aus dem Infobereich | Es gehört zu keiner Gruppe mehr und erscheint in seiner eigenen Größe | S |
| Ein Fenster kommt in einer anderen Größe zurück, als es auf seiner Karte aussieht | Schon unterwegs zeigt es sein neues Aussehen; es landet auf den Pixel genau | S |
| Sein neues Aussehen ist anders umbrochen als das alte | Das neue erscheint erst, wenn es fast das ganze Fenster füllt, und dann ganz, von einem Bild zum nächsten. So scheint nie die eine Fassung durch die andere. Kommt es unterwegs nicht, gilt das auch am Ende, wenn das Bild dem Fenster weicht | S, T |
| Ein Fenster verlangt mehr Platz, als seine Kachel hat | Die anderen werden schmaler, es überlappt nichts. Sagt das Programm seine Mindestgröße nicht vorher, merkt WuYou sie unterwegs und ordnet danach noch einmal | S |
| Drei Fenster: ein drittes kommt dazu, eines wird maximiert und wiederhergestellt, eines minimiert | Die anderen machen Platz, gehen und kommen gleichzeitig | S |
| Win+Pfeil links, rechts (Explorer beendet) | Das Fenster tauscht den Platz mit dem auf dieser Seite; ist dort keines, bleibt es stehen | S |
| Eines maximiert, dann Win+Pfeil links oder rechts | Es wird wiederhergestellt, die anderen kommen zurück | S |
| Win+D, Win+M (Explorer beendet) | Die Gruppe geht gemeinsam auf eine Karte und kommt beim zweiten Win+D gemeinsam zurück | S |
| Windows oder ein anderes Programm minimiert alle auf einmal | Die Gruppe bleibt zusammen auf einer Karte. Weil WuYou davon erst hinterher erfährt, fehlt das Fenster etwa eine Zehntelsekunde, bis sein Bild losfliegt | S |
| Windows oder das Programm holt sie selbst zurück | Sie stehen wieder an ihrem Platz, ohne dass noch ein Bild hinterherfliegt | S |

## Angedockte Fenster

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Maximieren, wiederherstellen, auch mit eigenen Knöpfen | Es wächst vom Rand aus und schrumpft dorthin zurück, nie leer | S |
| Maximiert oder breiter gezogen, dann minimieren | Zwei Schritte: Erst wird es so schmal wie angedockt, der Inhalt steht dabei still; dann gleitet es in den Rand. Dazwischen gibt es keine Pause | S, T |
| Maximieren und sofort minimieren | Von dort, wo es ist, in den Rand | S |
| Mit X schließen, auch wenn das Programm im Infobereich weiterläuft | Das Andocken ist vergessen, auch auf der Taskleiste. Beim nächsten Öffnen ist es ein gewöhnliches Fenster in seiner eigenen Größe | S, T |
| Das Programm öffnet sein Fenster wieder so schmal und hoch, wie es angedockt war | Es bekommt sofort seine eigene Größe zurück | S, T |
| Das Programm versteckt sein Fenster nur für einen Augenblick (unter 0,4 Sekunden) | Es bleibt angedockt | S |
| WuYou selbst startet neu, das Fenster ist noch offen | Es bleibt angedockt | S |
| Work&Flow ausschalten | Nichts ist mehr angedockt: Das Fenster gleitet an seinen alten Platz, in seiner alten Größe. Läge es dort über dem Fenster, mit dem du arbeitest, kommt es dahinter | S |
| Work&Flow wieder einschalten, auch sofort | Was noch offen ist, ist wieder angedockt; was inzwischen geschlossen wurde, nicht. Ein Fenster, das du inzwischen verschoben hast, merkt sich den neuen Platz | S |
| Work&Flow ausschalten, während das angedockte Fenster minimiert oder maximiert ist | Es bleibt minimiert oder maximiert und kommt beim Wiederherstellen an seinen alten Platz | S |
| Eine Datei anhängen: Das Programm öffnet ein Auswahlfenster | Das angedockte Fenster bleibt stehen, solange das Auswahlfenster offen ist, auch wenn du zwischendurch ein anderes Fenster anklickst. Das Auswahlfenster liegt immer davor | S |
| Datei gewählt oder abgebrochen | Es bleibt noch anderthalb Sekunden, damit das Programm wieder nach vorn kommen kann; arbeitest du woanders weiter, geht es dann | S |

## Programme, die nicht mitspielen

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Das Programm zeichnet langsam (70 ms je Größe) | Der Umriss bleibt fließend und wartet kurz; was noch fehlt, hat die Hintergrundfarbe des Fensters | S |
| Es zeichnet sehr langsam (300 ms) | Statt des Inhalts bewegt sich sein Bild | S |
| Es reagiert unterwegs nicht | Sein letztes Bild bleibt am Ziel stehen, bis es wieder reagiert (höchstens 15 Sekunden). Öffnest du davor etwas anderes, zum Beispiel den Task-Manager, macht es sofort Platz | S, C |
| Es reagiert schon beim Klick nicht | Sein Bild bleibt knapp eine Sekunde stehen. Danach ändert es seine Größe ohne Animation, sobald es wieder reagiert | S |
| Es wird unterwegs geschlossen oder stürzt ab | Sein Bild blendet weich aus, die anderen füllen den Platz | S |
| Es versteckt sich kurz, während es seine Größe ändert | Sein Bild überbrückt das | S |
| Es zeichnet neben den Bildschirmen erst einmal nichts | Das letzte gute Bild bleibt stehen, bis wieder etwas zu sehen ist; das Programm wird einmal zum Neuzeichnen aufgefordert | S, T |
| Es zeigt zuerst ein kleines Anmeldefenster (WeChat) und dann sein Hauptfenster | Beide erscheinen dort und so groß, wie das Programm sie öffnet; nichts wird gestreckt | S |
| Es zeichnet seinen Rahmen selbst | Es landet genau an seinem Platz und wächst nicht bei jedem Zurückholen | S |
| Es wird minimiert oder versteckt und meldet dabei falsche Ränder (VS Code, Claude, GitHub Desktop) | WuYou rechnet mit den Rändern, die es im gewöhnlichen Zustand hat. Das Fenster kommt in seiner richtigen Größe zurück, nie als winziges Fenster links oben | S, T |
| Es öffnet unterwegs einen Dialog | Der Dialog steht auf dem Bildschirm, notfalls holt WuYou ihn dorthin | S |
| Es setzt sich unterwegs selbst woandershin oder verschwindet in den Infobereich | Es endet dort, wo das Programm es haben will | S |
| Es maximiert oder minimiert sich unterwegs selbst, oder du tust es | Es ist sofort maximiert oder minimiert. WuYou prüft danach etwa eine Sekunde lang nach, dass es wirklich auf dem Bildschirm steht und sich seinen richtigen Platz gemerkt hat | S, T |
| Es lässt keine Aufnahme zu, oder sie bleibt leer | Statt des Inhalts bewegt sich sein Bild | S |

## Vollbild

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Video im Vollbild oder F11, danach wieder heraus; allein, in einer Gruppe, vorher maximiert | Das Programm wechselt sofort, wie überall in Windows. Danach steht das Fenster wieder an seinem Platz, die anderen sind unverändert | S |
| F11, während das Fenster noch wächst oder schrumpft | Es wächst von dort weiter ins Vollbild | S |
| Danach wieder heraus | Das Programm hat sich dann oft eine falsche Stelle gemerkt, außerhalb des Bildschirms. WuYou findet das Fenster dort und holt es nach etwa 0,2 Sekunden zurück | S, T |

## Einschalten, ausschalten, dazustellen

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Work&Flow wird eingeschaltet, egal wie viele Fenster offen, maximiert oder minimiert sind | Der Desktop ist leer, jedes Fenster hat eine Karte. Kein Genie-Effekt, kein Fenster holt sich die Mitte von selbst zurück | S |
| Work&Flow wird ausgeschaltet, mit Gruppe in der Mitte, Karten und angedockten Fenstern | Alles ist in die Taskleiste minimiert. Jedes Fenster kommt von dort in seiner eigenen Größe zurück: eines, das allein war, an seinen alten Platz, eines aus einer Gruppe in die Mitte | S |
| Nach dem Einschalten wird ein Fenster zum ersten Mal geholt, egal ob es vorher offen, minimiert oder schon vor WuYou minimiert war | Es wächst aus seiner Karte an seinen Platz, wie jedes Mal danach. Gibt es noch kein Bild von ihm, wächst die Karte mit dem Symbol des Programms, und unterwegs blendet sein Inhalt darüber | S |
| Ein Programm hat mehrere Fenster (zwei VS Code) | Eine Karte, ein Symbol mit zwei Punkten. Klick auf die Karte holt nur das Fenster, das man auf ihr sieht, das andere bleibt auf der Karte. Das X schließt ebenfalls nur dieses eine | S, U |
| Ein Fenster eines Programms gehört zu einer Gruppe mit einem anderen Programm, ein zweites nicht | Die Gruppe hat ihre eigene Karte, das zweite Fenster steht auf der Karte seines Programms | S, U |
| Fenster aus der Auswahl (Klick auf das Symbol) herausziehen | Es löst sich dort, wo man es gegriffen hat. In der Mitte losgelassen stellt es sich neben die Fenster dort, auf einer anderen Karte gehört es zu dieser Gruppe, neben den Karten steht es wieder für sich. Esc oder ein anderes Fenster im Vordergrund bringt es auf seine Karte zurück | S |
| Klick auf das Symbol unter einer Karte | Alle Fenster dieses Programms verteilen sich nebeneinander mit Bild und Titel, egal ob sie warten, in der Mitte stehen oder zu einer Gruppe gehören. Klick auf eines holt es nach vorn, seine Gruppe kommt mit. Esc, ein Klick daneben oder noch einmal auf das Symbol schließt, und die Tastatur gehört wieder dem Fenster davor | S, U |
| Work&Flow aus und wieder ein, auch sofort und mehrmals hintereinander, danach wird ein Fenster aus einer früheren Gruppe einzeln geholt | Es kommt in seiner eigenen Größe in die Mitte des Bildschirms. War es vor der Gruppe maximiert, kommt es maximiert | S, T |
| Eine halbe Bildschirmbreite von ganz oben bis ganz unten, übrig geblieben aus einer Gruppe oder vom Einrasten | Das gilt nicht als eigene Größe: Das Fenster bekommt 5/8 der Breite und 4/5 der Höhe | T |
| Angedocktes Fenster ins linke oder rechte Drittel ziehen und loslassen | Es stellt sich auf dieser Seite neben die Fenster, die gerade da sind | S, T |
| Angedocktes Fenster in die Mitte ziehen und loslassen | Es öffnet sich allein, in seiner alten Größe | S |
| Ein maximiertes Fenster hat nur die Größe seines Platzes in der Gruppe | WuYou bemerkt es nach etwa einer halben Sekunde und setzt es richtig | S, T |
| Ein Fenster war beim Weglegen maximiert und kommt jetzt mit einem anderen zusammen | Es kommt an seinen Platz neben dem anderen, nicht maximiert darüber. Allein geholt, ist es wieder maximiert | S, T |
| Zwei Fenster stehen schon, die eingeblendete Leiste geht weg | Die Leiste gleitet hinter den Fenstern weg, nie darüber | S |
| Die Taskleiste schaltet um, während ein langsames Programm seine letzte Größe noch nicht übernommen hat | Die verspätete Antwort zählt nicht als neuer Platz; das Fenster geht gleich an den richtigen | S |

## Rundherum

| Situation | Was zu sehen ist | Geprüft |
| --- | --- | --- |
| Zwei Fenster nebeneinander, dann der Vollbild-Knopf der Taskleiste (auch mehrmals schnell) | Leiste und Fenster gehen zusammen mit. Braucht Windows dafür lange, laufen die Bilder weiter. Bis 3.4.3 konnte WuYou dabei abstürzen | S, T |
| Maximiertes Fenster, Taskleiste aus oder ein, der Windows-Explorer läuft und gibt den Platz in mehreren Schritten frei | Der Rand geht in einem Zug zum Ziel, ohne umzukehren. Was das Programm im neuen Bereich noch nicht gezeichnet hat, erscheint nicht schwarz | S |
| Maximiertes Fenster, Taskleiste aus oder ein, Windows braucht lange für den neuen Bereich | Erst geht das Fenster in seiner neuen Größe ganz zum Ziel, dann erfährt Windows davon. Die Lücke liegt so in der Ruhe danach. Nur ohne laufende Bilder des Fensters erfährt Windows es sofort | S |
| … die App zeichnet sich dabei neu und liefert kurz schwarze oder falsch große Bilder | Das letzte vollständige Bild bleibt stehen, bis das Fenster selbst zu sehen ist | S |
| Eine App liefert mitten in der Bewegung kurz schwarze Bilder | Sie erscheinen nicht, das letzte vollständige Bild bleibt stehen | S, T |
| Ein Fenster ist unterwegs und bekommt ein neues Ziel | Es bleibt nicht erst stehen, sondern läuft weich in die neue Richtung weiter | S, T |
| Ein Fenster der Gruppe wird geschlossen, und zwei andere tauschen dabei die Plätze | Sie gehen nacheinander quer und hoch, wenn sie sonst übereinander lägen | T |
| WuYou beenden, während Explorer immer wieder neue Randstreifen meldet | WuYou endet trotzdem | C |
| WuYou startet, während schon Nachrichten auf es warten | Die Leiste steht sofort, WuYou fragt Explorer ohne Wartezeit nach seinem Platz am Rand | C, T |
| Eine Bewegung endet, während Windows noch den neuen Arbeitsbereich setzt | WuYou geht weiter, sobald Windows fertig ist | T |
| Taskleiste geht oder kommt, und der Windows-Explorer antwortet nicht | Nach höchstens 2 Sekunden geht es ohne die Antwort weiter, jedes Fenster wird an seinen Platz gebracht, der Platz am Rand kommt später nach | S, T |
| Ein Programm hält Windows beim neuen Arbeitsbereich auf | Nach höchstens 3 Sekunden geht es weiter, Windows wird später noch einmal gefragt | C |
| … dabei kehrt die Taskleiste um | Unterwegs dreht das Fenster an Ort und Stelle um. Ist es gerade angekommen, wartet die Umkehr, bis es selbst zu sehen ist. In der ersten halben Sekunde danach fehlt noch ein frisches Bild, dann geht der Rand in einem Schritt | S |
| … dabei wird das Fenster wiederhergestellt oder minimiert | Es geht von dort weg, wo es gerade zu sehen ist; Windows erfährt vom neuen Bereich danach | S |
| WuYou ist abgestürzt oder hängt und wird neu gestartet | Das neue WuYou wartet 8 Sekunden (ohne Fenster 12) auf eine Antwort, beendet dann das alte und läuft. Läuft das alte ganz normal, öffnen sich nur die Einstellungen | S |
| Taskleiste aus- und einblenden, auch schnell hintereinander und mitten in der Bewegung umgekehrt | Alle Fenster passen ihre Höhe gleichzeitig an und beginnen nach etwa einer Zehntelsekunde, zusammen mit der Leiste. WuYou weiß schon vor Windows, wie viel Platz danach frei ist, und sagt es Windows erst, wenn die Fenster angekommen sind: unterwegs gibt es keinen Halt. Neuer Inhalt erscheint sofort, ohne leere Lücke | S, T |
| … und der Inhalt am unteren Rand (Eingabefeld, Statuszeile) | Er geht mit der Unterkante mit, ohne zu springen. Nur beim allerersten Wechsel eines Fensters wird noch geschätzt, wo es sich dehnt | T |
| Zwei Fenster nebeneinander, ein drittes kommt über oder unter eines davon | Das vorhandene gibt genau auf der Seite des neuen nach, seine andere Kante steht still; das dritte kommt gleichzeitig | S, T |
| Dasselbe mit Programmen, die sich selbst in den neuen Platz setzen (Chrome, Claude, VS Code) | Kein Sprung und kein Fenster, das kurz am falschen Platz auftaucht: WuYou erkennt den eigenen Griff des Programms und setzt es zurück an seinen Platz | S, T |
| Karten werden gewechselt oder dazugeholt, während die Taskleiste noch aus- oder einblendet | Alle Fenster stehen danach im neuen Platz, keines ragt über den Bildschirm hinaus | S |
| Die Grafikkarte war im Ruhezustand (erstes Bild nach 170 ms) | Das Fenster bleibt so lange stehen, wie es ist; nichts verschwindet | S |
| Work&Flow wird unterwegs ausgeschaltet, ein Spiel startet, der Bildschirm ändert sich | Die Bewegung wird abgebrochen, alle Fenster sind sofort an ihrem Platz | S |
| Ein Fenster ist trotz allem neben den Bildschirmen liegen geblieben | WuYou erkennt das bei jedem Blick auf die Fenster (mehrmals in der Sekunde) und holt es zurück | S, T |
| Der Desktop von WuYou (Explorer beendet) liegt vor einem Fenster, das gerade zurückkommt | WuYou schiebt ihn sofort wieder nach hinten, solange sich etwas bewegt alle 30 Millisekunden | S |
| WuYou stürzt unterwegs ab | Der Wächterprozess holt jedes Fenster sofort zurück, spätestens der nächste Start | T, C |
| HDR-Bildschirm, Energiesparmodus, „Sparsam“, andere Bildschirme auf allen Seiten | Statt des Inhalts bewegt sich sein Bild | T, C |
| Kopiergeschützte Videos | Das Videobild kann während der Bewegung schwarz sein, wie bei jeder Aufnahme | C |
| Programme mit Administratorrechten | Windows lässt WuYou sie nicht bewegen; sie ändern ihre Größe ohne die Animation | C |
