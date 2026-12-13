# Referenz-Terminal (Türleser-Nachbau) – ESP32

![Deckel](../docs/renders/terminal/Terminal_Deckel_schwarz.png)

Das Terminal ist ein einfacher Nachbau eines Türlesers. Es **liest nur** und schreibt nie etwas auf eine Karte.

1. Der **PN532** liest NFC-Karten (13,56 MHz) und holt die UID. Es werden **nur MIFARE-Karten** akzeptiert (4-Byte-UID); NTAG/Ultralight (7-Byte-UID) werden abgewiesen.
2. Der **RDM6300** liest 125-kHz-Karten (EM410x) und holt die 10-stellige ID.
3. Die UID bzw. ID wird mit den Allowlists verglichen, die über das **WLAN-Portal** gepflegt werden (siehe unten; gespeichert im Flash/NVS).
4. **Erlaubt:** LED grün, Relais zieht 3 s an („Tür auf“), OK-Ton.
   **Nicht erlaubt:** LED rot, Fehlerton.
5. Im Ruhezustand leuchtet die LED dezent blau.

Jede gelesene Karte erscheint im seriellen Monitor (115200 Baud), z. B. `NFC: 04A1B2C3` oder `LF : 0A00B1C2D3`.

## Verkabelung

Den Steckplan gibt es auch als PDF: [`docs/Steckplan-Terminal.pdf`](docs/Steckplan-Terminal.pdf).

| Bauteil | Anschluss am ESP32 |
|---|---|
| **PN532** (I²C, Pins beschriftet als TXD/RXD) | VCC → 3V3, GND → GND, TXD (= SDA) → GPIO25, RXD (= SCL) → GPIO33 |
| **RDM6300** (125 kHz) | 5V → 5V, GND → GND, TX → **Spannungsteiler** (1 kΩ in Reihe, 2 kΩ nach GND) → GPIO16 |
| **Relais-Modul** (active-low) | DC+ → 5V, DC− → GND, IN → GPIO26 |
| **Buzzer-Modul** (aktiv, active-low) | I/O → GPIO27, VCC → 3V3, GND → GND |
| **WS2812** (1 LED) | DI → GPIO32, 5V → 5V, GND → GND |

Strom über USB-C am ESP32. Die Relaiskontakte (COM/NO/NC) sind potentialfrei und schalten nur einen Dummy. **Keine Netzspannung anschliessen.**

Das PN532-Modul läuft im **I²C-Modus** (Adresse `0x24`), auch wenn die Pins mit TXD/RXD beschriftet sind: TXD ist SDA, RXD ist SCL. Die Kabel bleiben dafür auf GPIO25/33. Beim Start zeigt der Monitor alle gefundenen I²C-Geräte, z. B. `I2C-Geraete: 0x24` und `PN532 FW 1.6`.

Ausserdem prüft die Firmware beim Start, ob an GPIO16 ein Signal vom RDM6300 ankommt. Fehlt es, erscheint `WARNUNG: GPIO16 ohne Signal`.

> Bei ESP32-Boards mit PSRAM (WROVER) ist GPIO16 belegt. Dann `RDM_RX` auf 13 ändern und das Kabel umstecken.

## Karten über das WLAN-Portal eintragen

Das Terminal spannt ein eigenes WLAN auf. Darüber werden die erlaubten Karten verwaltet – ohne Neu-Flashen.

1. Mit dem WLAN **`IIP-Terminal`** verbinden, Passwort **`12345678`**.
2. Das **Captive-Portal** öffnet sich automatisch (sonst http://192.168.4.1 aufrufen). Es ist die einzige Seite – man kann dort nur die Allowlists pflegen.
3. UID/ID als Hex eintippen und **hinzufügen** – getrennt für **NFC (13,56 MHz, nur MIFARE / 4-Byte-UID)** und **RFID (125 kHz)**. Einträge lassen sich mit **x** löschen.
4. Komfort: Hält man eine Karte ans Terminal, erscheint sie unter „Zuletzt gelesen" und kann mit **übernehmen** direkt in die Liste übernommen werden.

Treffer → LED grün, Relais zieht an. Die Listen bleiben im Flash erhalten (auch nach Stromausfall).

SSID und Passwort stehen als `AP_SSID` / `AP_PSK` in `src/main.cpp`.

> Nur eigene Karten verwenden. Das offene `12345678` ist absichtlich ein schwaches Demo-Passwort – für den edukativen Aufbau, nicht für echten Zutritt.

## Flashen

```bash
pio run -t upload --upload-port /dev/cu.usbserial-0001
pio device monitor -b 115200
```

## Einstellungen in `src/main.cpp`

| Konstante | Bedeutung |
|---|---|
| `AP_SSID` | Name des WLAN-Access-Points (Standard `IIP-Terminal`) |
| `AP_PSK` | WLAN-Passwort, mind. 8 Zeichen (Standard `12345678`) |
| `RELAY_ACTIVE_LOW` | `true`, wenn das Relais bei LOW anzieht |
| `DOOR_OPEN_MS` | wie lange die „Tür“ offen bleibt (ms) |
| `ACTIVE_BUZZER` | `true` = aktiver Buzzer, `false` = passiver Piezo |
| `BUZZER_ACTIVE_LOW` | `true`, wenn der Buzzer bei LOW tönt |
| `LF_DEBUG` | `1` = rohe RDM6300-Bytes im Monitor |

## Gehäuse

`case/`: Unterteil und Deckel schwarz, Inlays „NFC“ und „125 kHz“ weiss. Alle Renders im [Haupt-README](../README.md#referenz-terminal--958--1066-mm).

## Wichtig

- Der PN532 läuft über die Adafruit-PN532-Library (I²C). `Wire.begin(25, 33)` legt den Bus auf die richtigen Pins. Antwortet auf `0x24` niemand, wird der PN532 übersprungen, damit die Library nicht ~20 s in Timeouts hängt.
- Die zwei Meldungen `__pinMode(): Invalid pin selected` beim Start sind harmlos. Die Library versucht, die nicht benutzten IRQ- und Reset-Pins zu setzen.
- Das Terminal prüft nur die UID/ID. Diese Schwachstelle ist gewollt und soll zeigen, warum echte Zutrittssysteme mehr brauchen.
