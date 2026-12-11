# HA Remote – Home Assistant Fernbedienung für die UNA Watch

Steuere Licht, Rollläden, Schlösser, Szenen und mehr aus Home Assistant direkt vom Handgelenk.
Die Uhr zeigt dazu den aktuellen Zustand jedes Geräts (AN, AUS, OFFEN, ZU …).

*English: control Home Assistant from your UNA Watch. See [English quick start](#english-quick-start) below.*

## So funktioniert es

Die UNA Watch hat kein WLAN. Deshalb gibt es zwei Teile:

1. **Die App auf der Uhr** (`HaRemote_*.uapp`) – zeigt die Geräteliste und schreibt Befehle in eine Datei.
2. **Die Bridge auf deinem Computer** (`Bridge/ha_bridge.py`) – liest die Befehle, ruft Home Assistant auf und liefert die Zustände zurück.
   Sie bringt außerdem eine Einrichtungsseite mit, auf der du dein Home Assistant verbindest und die Geräte auswählst.

Die Bridge braucht nur Python 3, sonst nichts. Solange sie läuft und die Uhr am Rechner hängt, ist die Uhr verbunden.
Läuft keine Bridge, zeigt die App einen Hinweis mit dem QR-Code zu dieser Anleitung.

## Einrichten

1. **App installieren:** `HaRemote_1.2.0.uapp` auf das USB-Laufwerk der Uhr nach `Apps/HaRemote/` kopieren
   (Uhr per USB anschließen), dann die App einmal auf der Uhr starten.
2. **Bridge starten** (auf dem Rechner, an dem die Uhr hängt):

   ```bash
   python3 Bridge/ha_bridge.py
   ```

   Die Einrichtungsseite öffnet sich unter <http://localhost:8099>.
3. **Home Assistant verbinden:** Adresse und ein *langlebiges Zugriffstoken* eintragen.
   Das Token erzeugst du in Home Assistant unter *Profil → Sicherheit → Langlebige Zugriffstoken*.
4. **Uhr-Ordner wählen** (`…/Apps/HaRemote` auf dem Laufwerk der Uhr).
5. **Geräte wählen:** bis zu 8 Geräte antippen, umbenennen, sortieren, Aktion wählen – dann *Auf die Uhr speichern*.
6. HaRemote auf der Uhr neu öffnen. Die Liste ist da.

Das Token bleibt auf deinem Rechner (`~/.config/ha-remote/config.json`, nur für dich lesbar).
Die Einrichtungsseite ist nur lokal erreichbar.

## Bedienung

| Taste | Aktion |
|-------|--------|
| L1 / L2 | in der Liste hoch / runter |
| R1 | Befehl des gewählten Eintrags senden (z. B. umschalten) |
| R2 | App beenden |

## Fehlersuche

- **„Keine Bridge“ auf der Uhr:** Läuft `ha_bridge.py`? Ist als Uhr-Ordner `Apps/HaRemote` gewählt? Mit R1 gelangst du trotzdem zur Liste.
- **Zustand zeigt „?“:** Home Assistant ist nicht erreichbar oder die Entität gibt es nicht. Die Bridge schreibt den Grund in ihr Terminal.
- **Szenen und Skripte zeigen „--“:** Sie haben keinen sinnvollen Zustand. Nach dem Senden erscheint kurz „OK“.

## Dateiformat (zum Selbst-Bearbeiten)

`items.txt` im App-Ordner, eine Zeile je Gerät: `Label|entity_id|aktion`
(UTF-8, höchstens 8 Zeilen, Label ≤ 23 Bytes, Aktion ≤ 15 Zeichen; die Uhr-Schrift kann ASCII sowie Ä Ö Ü ä ö ü ß).

## Per Bluetooth statt USB (ab Bridge 1.2, noch ungetestet an der echten Uhr)

Die Bridge kann die Dateien der App über den BLE-Dateidienst der Uhr lesen und schreiben (`Bridge/ble_fts.py`),
ohne USB-Kabel. Der Rechner (Laptop, Server) muss in Bluetooth-Reichweite der Uhr stehen.

```bash
pip install bleak
bluetoothctl            # Uhr einmalig koppeln: scan on, pair <ADRESSE>, trust <ADRESSE>
python3 Bridge/ha_bridge.py --ble <ADRESSE>
```

Hinweise: Die Uhr verbindet sich nur mit gekoppelten Geräten. Ob sie gleichzeitig mit dem Handy und dem Rechner
verbunden sein kann, ist nicht geprüft. Ist das Handy verbunden, kann der Rechner evtl. nicht dazukommen.

### Geräte am Handy einstellen (ab 1.2.0)

In der UNA-Handy-App → HA Remote → Einstellungen: bis zu 8 Geräte mit Entity-ID, Name und Aktion
(Name/Aktion leer = automatisch). Die Uhr liest das beim **nächsten Start der App** und schreibt daraus
`items.txt`. Die Bridge liest dieselbe Datei, Schalten und Zustände laufen weiter über sie.
Ist am Handy keine Entity eingetragen, bleibt `items.txt` unverändert.
Die Feldliste wird mit `python3 Tools/gen_config.py` erzeugt (Manifest + C++-Tabelle).

## English quick start

1. Copy `HaRemote_1.2.0.uapp` to `Apps/HaRemote/` on the watch's USB drive and start the app once on the watch.
2. On the computer the watch is plugged into, run `python3 Bridge/ha_bridge.py` (Python 3 only, no packages).
3. A setup page opens at <http://localhost:8099>: enter your Home Assistant URL and a long-lived access token
   (Profile → Security), choose the watch folder, pick up to 8 entities, save.
4. Reopen the app on the watch. The token stays on your computer.

## Entwicklung / Development

- `Software/` – die Uhr-App (Service + LVGL-GUI), basiert auf dem Tutorial *ScrollMenu* des UNA SDK
- `Bridge/` – `ha_bridge.py` (Bridge + Einrichtungsseite) und `setup.html`
- `Tools/make_qr.py` – erzeugt den QR-Code der App: `pip install segno && python3 Tools/make_qr.py <URL>`

Simulator (Linux): `export UNA_SDK=<pfad>/una-sdk`, dann in `Software/Apps/LVGL-GUI/simulator`
`cmake -S . -B build -G Ninja && cmake --build build`, Start mit `--headless --script … --fs-root …`.
Uhr-Build (`.uapp`): siehe das SDK, Skill `una-build-uapp`; die Version setzt man mit `-DBUILD_VERSION=1.0.1`.
