# IIP – RFID/NFC-Projekt (HSLU)

Drei selbst gebaute Geräte rund um RFID und NFC: ein Türleser, ein NFC-Handgerät und ein RFID-Reader mit Proxmark3. Das Projekt ist **edukativ und defensiv**. Es zeigt, wie einfach Zutrittskarten gelesen werden können, und verwendet dafür nur eigene Karten.

| Ordner | Gerät | Hardware | Was es macht |
|---|---|---|---|
| [`terminal/`](terminal/) | **Referenz-Terminal** | ESP32, PN532, RDM6300, Relais, Buzzer, WS2812 | Nachbau eines Türlesers. Liest NFC- (13,56 MHz) und 125-kHz-Karten und öffnet bei einer erlaubten Karte das Relais („Tür auf“). |
| [`nfc-reader/`](nfc-reader/) | **NFC-Reader** | ESP32, PN532, ST7735S-Display, Drehencoder, WS2812 | Handgerät mit Menü. Liest NFC-Karten, speichert sie, zeigt den Inhalt an, schreibt den Dateninhalt zurück und erlaubt die manuelle UID-Eingabe. |
| [`rfid-reader-pi/`](rfid-reader-pi/) | **RFID-Reader** | Raspberry Pi 4B, Proxmark3 Easy, ST7735S-Display, Drehencoder, WS2812 | Menü für den Proxmark3. Liest 125-kHz- und 13,56-MHz-Karten, speichert sie und verbindet sich per Encoder mit dem WLAN. |

NFC-Reader und RFID-Reader haben dieselbe Bedienung und denselben Bildschirm-Look: **drehen** = auswählen, **klicken** = bestätigen, **lang drücken** = zurück.

## Gehäuse

Alle Gehäuse sind für den 3D-Druck gemacht (Bambu Lab, PLA). Die STL-Dateien liegen im Ordner `case/` des jeweiligen Geräts.

### Referenz-Terminal – 95.8 × 106.6 mm
| Unterteil | Deckel | Inlay NFC | Inlay 125 kHz |
|---|---|---|---|
| ![](docs/renders/terminal/Terminal_Base_schwarz.png) | ![](docs/renders/terminal/Terminal_Deckel_schwarz.png) | ![](docs/renders/terminal/Terminal_Deckel_Inlay_NFC_weiss.png) | ![](docs/renders/terminal/Terminal_Deckel_Inlay_125kHz_weiss.png) |

Gehäuse schwarz, Inlays weiss (Farbwechsel). [`Terminal_Druckplatte_BambuStudio.3mf`](terminal/case/Terminal_Druckplatte_BambuStudio.3mf) enthält die fertig angeordnete Druckplatte.

### NFC-Reader – 52 × 106 mm
| Unterteil | Farb-Inlay | Deckel |
|---|---|---|
| ![](docs/renders/nfc-reader/NFC_Base.png) | ![](docs/renders/nfc-reader/NFC_Base_Inlay_Farbe.png) | ![](docs/renders/nfc-reader/NFC_Deckel.png) |

### RFID-Reader (Raspberry Pi) – 135.8 × 65 mm
| Unterteil | Farb-Inlay | Deckel |
|---|---|---|
| ![](docs/renders/rfid-reader-pi/RFID_Unterteil.png) | ![](docs/renders/rfid-reader-pi/RFID_Unterteil_Inlay_Farbe.png) | ![](docs/renders/rfid-reader-pi/RFID_Deckel.png) |

### Encoder-Knöpfe
Drehknöpfe für die EC11-/KY-040-Encoder von NFC-Reader und RFID-Reader (Ø 16 mm), in [`encoder-knobs/`](encoder-knobs/):

| Datei | Beschreibung |
|---|---|
| `EC11_Knob_Plum_13mm.stl` | Knopf, 13 mm hoch |
| `Knob_16mm.stl` | Knopf, 16 mm hoch |
| `EncoderKnob.3mf` | Knopf als 3MF |

## Schnellstart

ESP32-Geräte (PlatformIO):

```bash
brew install platformio
cd terminal                      # oder: cd nfc-reader
pio run -t upload                # bauen und flashen
pio device monitor -b 115200     # serielle Ausgabe
```

Raspberry Pi: siehe [`rfid-reader-pi/README.md`](rfid-reader-pi/README.md).

## Ordnerstruktur

```
terminal/         Firmware (PlatformIO), case/ (STL + 3MF), docs/ (Steckplan)
nfc-reader/       Firmware (PlatformIO), case/ (STL)
rfid-reader-pi/   pm3_menu.py, Startskript, systemd-Dienst, case/ (STL)
encoder-knobs/    Drehknöpfe für die Encoder (STL + 3MF)
docs/             Renders der Gehäuse, Badge-Cloner-Bauplan
archiv/           ältere Toolkit-Firmware (v1, OLED + I2C)
```

Die Bibliothek in `lib/PN532` ist eine leicht angepasste Version der [elechouse PN532-Library](https://github.com/elechouse/PN532) (`inListedTag`, `lastSAK`).

## Hinweise

- Nur eigene Karten verwenden.
- Das Terminal prüft absichtlich nur die UID bzw. die EM410x-ID. Genau diese Schwachstelle soll das Projekt zeigen: Echte Zutrittssysteme sollten sich nie allein auf die UID verlassen.
- Im Repo stehen nur Platzhalter-UIDs. Eigene Karten nur lokal eintragen.
