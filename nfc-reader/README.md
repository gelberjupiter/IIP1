# NFC-Reader – ESP32

![Unterteil](../docs/renders/nfc-reader/NFC_Base.png)

Handgerät mit Farbdisplay und Drehencoder. Es liest NFC-Karten (13,56 MHz), speichert sie im Flash und kann Inhalte wieder auf eine Karte schreiben.

## Funktionen

- **Karte lesen:** UID, Kartentyp und Inhalt (MIFARE Classic 1K mit Standard-Schlüsseln, MIFARE Ultralight, NTAG213/215/216)
- **ID manuell eingeben:** UID per Encoder als Hex eintippen (4 Byte MIFARE oder 7 Byte NTAG/UL) und als Karte speichern – gleiche Bedienung wie auf dem RFID-Reader
- **Speichern:** bis zu 30 Karten im Flash (LittleFS)
- **Gespeicherte Karten:** ansehen (Hex), löschen, Inhalt auf eine Karte gleichen Typs zurückschreiben
- **Text schreiben:** NDEF-Text auf NTAG/Ultralight, Eingabe per Encoder

Geschrieben wird **nur der Datenbereich**. UID, Block 0 und Sektor-Trailer werden nie verändert.

## Bedienung

| Aktion | Wirkung |
|---|---|
| Drehen | Auswahl bewegen / scrollen |
| Klicken | auswählen / bestätigen |
| Lang drücken (0,7 s) | zurück / abbrechen |

## Verkabelung

| Bauteil | Anschluss am ESP32 |
|---|---|
| **PN532** (UART/HSU, beide DIP-Schalter **OFF**) | TXD → GPIO26, RXD → GPIO13, VCC → 3V3, GND → GND |
| **ST7735S** 1.8" (SPI) | SCK → GPIO18, SDA/MOSI → GPIO23, CS → GPIO5, DC → GPIO16, RST → GPIO17, BLK → GPIO4, VCC → 3V3, GND → GND |
| **WS2812** (1 LED) | DI → GPIO27 (330 Ω), 5V → VIN, GND → GND |
| **Drehencoder** (KY-040) | SA → GPIO32, SB → GPIO33, SW → GPIO25, VCC → 3V3, GND → GND |

Flackert das Display beim Lesen, den PN532 an VIN/5V statt an 3V3 hängen.

## Flashen

```bash
pio run -t upload
pio device monitor -b 115200
```

## Wichtig

- `nfc.begin()` wird absichtlich **nicht** aufgerufen. Es würde Serial2 auf GPIO16/17 legen, also auf DC/RST des Displays.
- Der Encoder-Taster ist bei manchen Modulen active-high. Die Firmware misst deshalb beim Start den Ruhepegel.
- Wackelkontakte an VCC (z. B. geklebte Kabel) führen zu Abstürzen beim Lesen.

## Gehäuse

`case/`: Unterteil, Farb-Inlay und Deckel. Renders im [Haupt-README](../README.md#nfc-reader--52--106-mm).
