# Hardware-Abnahme Sanja Box v1 (nur MP3)

Ein Durchgang auf der echten Box, bevor PR #33 nach `main` geht. Die Reihenfolge
ist so gewählt, dass jeder Abschnitt auf dem vorigen aufbaut. Firmware ohne
Spotify (Standard, ADR 0004). Hakt ab, was passt; was nicht passt, mit
Log-Ausschnitt notieren (siehe „Wenn etwas nicht passt“ am Ende).

Die Zahlen in Klammern sind die Tickets mit den Abnahmekriterien.

## 0. Vorbereitung

- [ ] SD-Karte (FAT32) mit mindestens zwei Ordnern auf oberster Ebene, z. B.
      `Bobo/` mit 3+ MP3s (`01 …`, `02 …`, `10 …`, um die Sortierung zu sehen)
      und `Lieder/` mit 2+ MP3s. Ein Track sollte länger als 1 Minute sein.
- [ ] Mindestens drei Karten: zwei zum Anlernen, eine bleibt unbekannt.
- [ ] Kopfhörer, Multimeter, USB-Kabel, iPhone im Heim-WLAN.
- [ ] Firmware bauen: `scripts/build-firmware.sh` (ohne Spotify).
- [ ] Box komplett löschen, damit die Ersteinrichtung wie bei einer neuen Box
      läuft: `python -m esptool --chip esp32 erase_flash`, dann flashen
      (README, „Flash (USB)“). Achtung: Das löscht auch angelernte Karten und
      Konten.
- [ ] Serielles Log mitlaufen lassen (`idf.py -p /dev/ttyUSB0 monitor` oder
      ein anderes Terminal mit 115200 Baud).

## 1. Start und Karten-Feedback (#18)

- [ ] Beim Einschalten läuft die Boot-Animation auf dem Ring.
- [ ] Log zeigt „built without Spotify: SD Folders only“.
- [ ] Unbekannte Karte auflegen: Ring blinkt rot.

## 2. Ersteinrichtung vom iPhone (#24)

- [ ] Die Box öffnet das offene WLAN **Sanja-Box**.
- [ ] iPhone verbinden: Das Captive-Portal öffnet die Web App (sonst
      `http://192.168.4.1`).
- [ ] Erstes Elternkonto anlegen, dann das Heim-WLAN eintragen.
- [ ] Die App meldet, dass die Box im WLAN ist; das Sanja-Box-WLAN verschwindet
      etwa eine Minute später.
- [ ] Zurück im Heim-WLAN: `http://sanja-box.local` öffnet die App, Login klappt.

## 3. Home-Screen-App (#25)

- [ ] Safari → Teilen → „Zum Home-Bildschirm“: Die App öffnet im Vollbild.
- [ ] Nach App-Wechsel und am nächsten Tag noch eingeloggt.
- [ ] Unter Einstellungen gibt es **keinen** Spotify-Bereich.
- [ ] Zweites Elternkonto anlegen klappt; ein drittes wird abgelehnt.
- [ ] (Wenn möglich) zweites WLAN speichern, z. B. Handy-Hotspot: Box nimmt das
      WLAN, das in Reichweite ist.

## 4. MP3s hochladen (#27)

- [ ] SD-Bereich zeigt die Ordner von der Karte.
- [ ] Neuen Ordner anlegen, mehrere MP3s auf einmal vom iPhone hochladen;
      Fortschritt wird angezeigt.
- [ ] Hochgeladene Dateien stehen in Dateinamen-Reihenfolge (`2 …` vor `10 …`).

## 5. Karten anlernen (#26)

- [ ] „Card hinzufügen“, Karte auflegen: Die App erkennt sie.
- [ ] Beim Anlernen gibt es nur die Ordner-Auswahl, keine Spotify-Option.
- [ ] Karte A → `Bobo`, Karte B → den hochgeladenen Ordner zuweisen.
- [ ] Karte A auflegen: Ring blinkt grün, erster Track spielt.

## 6. Abspielen (#19, #20)

- [ ] Karte A spielt `Bobo` ab dem ersten Track, in Dateinamen-Reihenfolge.
- [ ] Karte abnehmen: Wiedergabe pausiert.
- [ ] Mitten im Track abnehmen und wieder auflegen: Es geht innerhalb von etwa
      1 s an derselben Stelle weiter.
- [ ] Karte B auflegen: Inhalt wechselt. Danach Karte A: A macht dort weiter,
      wo sie war.
- [ ] Ordner bis zum Ende laufen lassen (Next drücken bis zum letzten Track):
      Der letzte Ton ist ganz zu hören, die Wiedergabe stoppt; Karte neu
      auflegen startet von vorn.
- [ ] Box mit aufgelegter Karte ausschalten und wieder einschalten: Die Karte
      spielt direkt los, an der gemerkten Stelle.
- [ ] „Jetzt“ in der App zeigt Karte und Track.

## 7. Tasten und Fortschrittsring (#21)

- [ ] Play/Pause schaltet zwischen Spielen und Pause.
- [ ] Next springt zum nächsten Track.
- [ ] Prev nach mehr als 3 s Spielzeit: aktueller Track von vorn.
- [ ] Prev innerhalb der ersten 3 s: vorheriger Track.
- [ ] Der Ring füllt sich, während der Track läuft.

## 8. Lautstärke und Kopfhörer (#22)

- [ ] Drehregler ändert die Lautstärke und zeigt sie 2 s lang auf dem Ring.
      Richtung stimmt (sonst menuconfig „Reverse the encoder direction“), ein
      Klick ist ein Schritt (sonst „Encoder counts per detent“).
- [ ] Lautsprecher geht nicht über die Grenze hinaus (Standard 24 von 30).
- [ ] Kopfhörer einstecken: Lautsprecher aus, Lautstärke auf höchstens 16.
- [ ] Kopfhörer ziehen: Lautsprecher wieder an.
- [ ] Kopfhörer beim Einschalten schon drin: Lautsprecher bleibt aus.

## 9. Einstellungen (#28)

- [ ] Lautstärkegrenze, Helligkeit und Auto-Aus in der App ändern: wirkt sofort,
      ohne Neustart.
- [ ] Nach Aus- und Einschalten sind die Werte noch da.
- [ ] Startlautstärke gilt ab dem nächsten Einschalten.

## 10. Strom und Akku (#23)

- [ ] Drehregler 2 s halten: Box geht aus. Drücken: Box wacht auf, Karte macht
      an der gemerkten Stelle weiter.
- [ ] Auto-Aus testweise auf 1 Minute: Box geht ohne Wiedergabe von selbst aus.
      Danach wieder auf 10 stellen.
- [ ] Kurz auf den Drehregler tippen: Ring zeigt den Akkustand.
- [ ] **Kalibrieren:** Ohne USB die Spannung am Akku mit dem Multimeter messen
      und mit „battery: … mV“ im Log vergleichen. Differenz notieren und in
      menuconfig unter „Battery voltage correction“ eintragen (Standard −40 mV).
- [ ] Akkustand in „Jetzt“ wirkt plausibel. (Zwischen 20 und 90 % ist die
      Anzeige bei LiFePO4 grob, das ist erwartet.)
- [ ] Optional, wenn Zeit ist: Box mit Musik leer laufen lassen. Bei etwa
      3,05 V blinkt der Ring jede Minute orange, bei etwa 2,9 V geht die Box
      selbst aus und merkt sich die Stelle.

## 11. Ohne WLAN, z. B. im Auto (#24)

- [ ] Heim-WLAN aus oder Box außer Reichweite: Karten spielen weiter, die Box
      öffnet **kein** Sanja-Box-WLAN.
- [ ] Prev + Next 5 s halten: Ring blinkt weiß, Sanja-Box-WLAN geht auf.

## 12. Ordner löschen, Karten sichern (#27, #26)

- [ ] Ordner löschen, den eine Karte nutzt: Die Karte steht als „fehlt“ in der
      App; Auflegen spielt nichts, die Box hängt nicht.
- [ ] Karte umbenennen behält die Stelle; neu zuweisen startet von vorn.
- [ ] Karte löschen: Sie ist danach unbekannt (rot).
- [ ] Karten exportieren. (Den Import auf einer zurückgesetzten Box prüft
      Abschnitt 14.)

## 13. Firmware-Update aus der App (#29)

- [ ] `version.txt` hochzählen (z. B. 0.1.1), neu bauen.
- [ ] In der App unter Firmware `build/sanja-box.bin` installieren: Box startet
      neu, die App zeigt die neue Version.
- [ ] Karten, Stellen, Einstellungen und Konten sind noch da.
- [ ] Optional: Rollback-Test (README, „Testing the rollback“). Die Box kommt
      mit der vorherigen Version zurück.

## 14. Löschen und Zurücksetzen (#34, #25)

- [ ] Ein Netzwerk löschen, auf dem die Box gerade nicht ist: verschwindet.
- [ ] Das aktuelle Netzwerk löschen: Box wechselt ins andere gespeicherte;
      ist keins mehr da, öffnet sie das Sanja-Box-WLAN.
- [ ] Zweites Elternkonto löschen: dessen Sitzung ist sofort beendet.
- [ ] Prev + Play/Pause + Next 10 s halten: Ring blinkt weiß, die App startet
      mit der Ersteinrichtung; Karten, Stellen, WLAN und SD bleiben.
- [ ] Optional: nach `erase_flash` und Ersteinrichtung den Export von oben
      importieren: Alle Karten spielen wieder.

## Wenn etwas nicht passt

Abschnitt und Punkt notieren, was passiert ist und was erwartet war, und die
Log-Zeilen um den Zeitpunkt herum mitschicken. Dann reparieren wir es vor dem
Merge.
