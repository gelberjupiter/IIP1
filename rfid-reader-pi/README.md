# RFID-Reader – Raspberry Pi + Proxmark3

![Unterteil](../docs/renders/rfid-reader-pi/RFID_Unterteil.png)

Ein Raspberry Pi 4B steuert einen Proxmark3 Easy über USB. Bedient wird er wie der NFC-Reader mit Display und Drehencoder, und er sieht auch gleich aus: gleiche 5×7-Pixelschrift, gleiche Farben, gleiche Positionen.

## Funktionen

- **Karte lesen:** 125 kHz (LF) und 13,56 MHz (HF), danach speichern
- **ID manuell eingeben:** UID/ID per Encoder als Hex eintippen (EM410x oder MIFARE-UID), dann speichern oder direkt auf eine Karte schreiben
- **Gespeicherte Karten:** anzeigen, kopieren, löschen (`~/pm3_cards.json`)
- **Netzwerk:** WLAN auswählen, Passwort per Encoder eingeben, IP für SSH anzeigen
- **Info**

Kopieren funktioniert technisch nur bei bestimmten Kartentypen (LF EM410x → T5577, HF MIFARE-UID → Magic Card Gen1a). Nur eigene Karten verwenden.

## Verkabelung (Pin = physischer Pin am Header)

| Bauteil | Anschluss am Pi |
|---|---|
| **ST7735S** (SPI) | BLK → Pin 12 (GPIO18), CS → Pin 24 (GPIO8), DC → Pin 18 (GPIO24), RST → Pin 22 (GPIO25), SDA → Pin 19 (GPIO10), SCL → Pin 23 (GPIO11), VCC → Pin 1, GND → Pin 6 |
| **Drehencoder** | SA → Pin 11 (GPIO17), SB → Pin 13 (GPIO27), SW → Pin 15 (GPIO22), VCC → Pin 17, GND → Pin 9 |
| **WS2812** | DI → Pin 32 (GPIO12), 5V → Pin 2, GND → Pin 34 |
| **Proxmark3 Easy** | USB |

## Installation

```bash
scp pm3_menu.py start_menu.sh iip@<pi>:/home/iip/
ssh iip@<pi>
chmod +x ~/start_menu.sh
sudo cp pm3menu.service /etc/systemd/system/
sudo systemctl enable --now pm3menu
```

Voraussetzungen auf dem Pi: Proxmark3-Client (`pm3`), venv `~/tft` mit `luma.lcd`, `gpiozero` und `rpi_ws281x`.

| Datei | Zweck |
|---|---|
| `pm3_menu.py` | das Menü |
| `start_menu.sh` | Startskript: wartet 10 s, aktiviert das venv, startet das Menü |
| `pm3menu.service` | systemd-Dienst für den Autostart |

## Update ohne sudo

```bash
scp pm3_menu.py iip@<pi>:/home/iip/.pm3_menu.new
ssh iip@<pi> mv /home/iip/.pm3_menu.new /home/iip/pm3_menu.py
```

Das Menü merkt, dass sich die Datei geändert hat, und startet sich selbst neu.

## Wichtig

- `nmcli` wird immer mit `LC_ALL=C` aufgerufen, weil die deutsche Ausgabe sonst nicht erkannt wird.
- WS2812 und Analog-Audio vertragen sich nicht: `dtparam=audio=off` in `/boot/firmware/config.txt` setzen und `snd_bcm2835` blacklisten.
- Der Encoder-Taster wird automatisch als active-high oder active-low erkannt.

## Gehäuse

`case/`: Unterteil, Farb-Inlay und Deckel. Renders im [Haupt-README](../README.md#rfid-reader-raspberry-pi--1358--65-mm).
