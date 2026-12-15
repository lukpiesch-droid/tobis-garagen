# Garage Tobi

Torsteuerung für **Haupttor**, **Werkzeuggarage**, **Magazin** und **Garage Manuela** mit zwei ESP32.
Bedienung über eine Web-App direkt vom ESP32 – auf iPhone, iPad und Android, auch als App auf dem Home-Bildschirm.

**Installation und Updates:** https://lukpiesch-droid.github.io/tobis-garagen/

## Aufbau

| ESP32 | Aufgabe | Ausgänge (low-aktiv) |
|---|---|---|
| Nr. 1 | Haupttor | GPIO 26 |
| Nr. 2 | Nebentore | GPIO 27 Werkzeuggarage · GPIO 23 Magazin · GPIO 25 Garage Manuela |

- Beide ESP32 sind im **Router-WLAN** (mDNS `garage-nr1.local`, `garage-nr2.local`) und haben zusätzlich das WLAN **„Tobias“** als Notweg (`http://192.168.4.1`).
- Zwischen Nr. 1 und Nr. 2 läuft **ESP-NOW** (Long Range, bei Problemen automatisch normale Rate), verschlüsselt und gegen Wiederholung geschützt. Jedes Handy bedient alle Tore über jeden ESP32.
- Alle Einstellungen werden zwischen beiden ESP32 **zusammengeführt** – auch Änderungen, die gemacht wurden, während einer der beiden nicht erreichbar war.

## Funktionen

- **Anmeldung** mit Admin- oder Gast-PIN. Die PIN wird nie übertragen (X25519 + PBKDF2-Nachweis); danach hat jedes Handy einen eigenen Schlüssel, jede Anfrage ist signiert (HMAC, Wiederholungsschutz).
- **Bis zu 40 Handys**: umbenennen, sperren, freigeben, entfernen. Optional müssen neue Gäste erst freigegeben werden.
- **Rechte pro Handy**: erlaubte Tore, zwei Zeitfenster mit Wochentagen, Ablaufdatum, Auto-Zu pro Tor (10 s – 4 h), Auto-Auf.
- **Einmal-Codes für Besucher**: Tor-Codes (öffnen einmal, schließen nach 5/3/1 min) und Gast-Codes (einmalige Anmeldung mit Name, befristet). Teilen per WhatsApp, SMS, E-Mail.
- **Auto-Zu** (Standard + pro Handy) mit Countdown und „Abbrechen“ in der App.
- **Auto-Auf bei Annäherung** ohne App: der ESP32 erkennt das Handy am WLAN-Funk (Abwesenheit → schwaches → starkes Signal). Öffnet nur ein Tor, das als „zu“ gilt.
- **Optionale Endlagen-Kontakte** („Tor zu“) pro Tor – dann ist der Torzustand echt statt geschätzt.
- **Protokoll** im Flash: wer hat wann welches Tor bedient, Anmeldungen, Systemereignisse (beider ESP32).
- **WLAN-Wechsel** in der App mit Test und Rückfall, gemeinsam für beide ESP32.
- **Updates** über das Internet (GitHub, HTTPS, SHA-256) oder per Datei, für beide ESP32 von einer Stelle aus. Automatischer Rückfall auf die alte Firmware, falls die neue nicht sauber startet.
- **Uhr** aus dem Internet (Sommer-/Winterzeit automatisch), sonst vom Handy; Nr. 2 übernimmt die Zeit von Nr. 1.
- **BOOT-Taste**: 3 s = Wartungsmodus (Admin-PIN neu setzen, neu koppeln), 10 s = Werkseinstellungen.

## Erste Inbetriebnahme

1. Auf der [Installationsseite](https://lukpiesch-droid.github.io/tobis-garagen/) Nr. 1 und Nr. 2 per USB installieren (Chrome/Edge).
2. Mit dem WLAN „Tobias“ verbinden (Passwort `garage-tobi`), `http://192.168.4.1` öffnen, Ersteinrichtung an **Nr. 1**.
3. Einstellungen → ESP32 Nr. 2 · Funk → **Jetzt koppeln**. Nr. 2 übernimmt alles.
4. Einstellungen → WLAN & Heimnetz → Netz wählen.

## Dateien

| Pfad | Inhalt |
|---|---|
| `firmware/` | Update-Dateien (`tobi-garage-nr1-….bin`, `…nr2-….bin`) und `manifest.json` für das Internet-Update |
| `install/` | USB-Installation (ESP Web Tools): Bootloader, Partitionstabelle (2 × 1,9 MB App), App |
| `src/firmware/TobiGarage/` | Firmware (Arduino, ESP32-Core 3.3.11) |
| `src/ui/` | Web-App (wird gzip-komprimiert in die Firmware eingebaut) |
| `src/host/` | PC-Simulation beider ESP32 mit echtem Firmware-Kern |
| `src/tests/` | Krypto-Testvektoren, API-Tests (60), Browser-Tests |

## Selbst bauen

- Arduino IDE: `src/firmware/TobiGarage/TobiGarage.ino` öffnen, Board „ESP32 Dev Module“, Partition „Minimal SPIFFS (1.9MB APP with OTA)“ oder „Default“. Für **Nr. 2** in `tg_config.h` `#define TG_NODE 2` setzen.
- Kommandozeile: `python3 src/tools/release.py .` baut Web-App, beide Firmwares, Installer und `manifest.json` (Umgebungsvariablen `ARDUINO_CLI`, `CTAGS_DIR` bei Bedarf).
- Simulation: `src/host/fetch_deps.sh`, `make -C src/host`, dann `src/host/tgsim --fresh --www src/ui/dist` → Nr. 1 auf `http://localhost:8081`, Nr. 2 auf `:8082`. Tests: `node src/tests/api_test.js`.

Im Code und in den Binärdateien stehen **keine Passwörter oder Schlüssel** – alles wird bei der Einrichtung auf den Geräten erzeugt.
