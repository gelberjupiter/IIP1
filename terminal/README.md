# Referenz-Terminal (Türleser-Nachbau) – ESP32

![Deckel](../docs/renders/terminal/Terminal_Deckel_schwarz.png)

Das Terminal ist ein einfacher Nachbau eines Türlesers. Es **liest nur** und schreibt nie etwas auf eine Karte.

1. Der **PN532** liest NFC-Karten (13,56 MHz) und holt die UID.
2. Der **RDM6300** liest 125-kHz-Karten (EM410x) und holt die 10-stellige ID.
3. Die UID bzw. ID wird mit den Listen `ALLOWED_NFC_UIDS[]` und `ALLOWED_LF_IDS[]` in `src/main.cpp` verglichen.
4. **Erlaubt:** LED grün, Relais zieht 3 s an („Tür auf“), OK-Ton.
   **Nicht erlaubt:** LED rot, Fehlerton.
5. Im Ruhezustand leuchtet die LED dezent blau.

Jede gelesene Karte erscheint im seriellen Monitor (115200 Baud), z. B. `NFC: 04A1B2C3` oder `LF : 0A00B1C2D3`.

## Verkabelung

Den Steckplan gibt es auch als PDF: [`docs/Steckplan-Terminal.pdf`](docs/Steckplan-Terminal.pdf).

| Bauteil | Anschluss am ESP32 |
|---|---|
| **PN532** (UART/HSU, beide DIP-Schalter **OFF**) | VCC → 3V3, GND → GND, TXD → GPIO25, RXD → GPIO33 |
| **RDM6300** (125 kHz) | 5V → 5V, GND → GND, TX → **Spannungsteiler** (1 kΩ in Reihe, 2 kΩ nach GND) → GPIO16 |
| **Relais-Modul** (active-low) | DC+ → 5V, DC− → GND, IN → GPIO26 |
| **Buzzer-Modul** (aktiv, active-low) | I/O → GPIO27, VCC → 3V3, GND → GND |
| **WS2812** (1 LED) | DI → GPIO32, 5V → 5V, GND → GND |

Strom über USB-C am ESP32. Die Relaiskontakte (COM/NO/NC) sind potentialfrei und schalten nur einen Dummy. **Keine Netzspannung anschliessen.**

Die Firmware probiert beim Start beide Reihenfolgen von TX/RX (25/33 und 33/25), vertauschte Kabel sind also kein Problem.

> Bei ESP32-Boards mit PSRAM (WROVER) ist GPIO16 belegt. Dann `RDM_RX` auf 13 ändern und das Kabel umstecken.

## Eigene Karte eintragen

1. Firmware flashen und den Monitor öffnen.
2. Karte an das Terminal halten und die UID/ID im Monitor ablesen.
3. In `src/main.cpp` eintragen (Grossbuchstaben, ohne Leerzeichen):

   ```cpp
   const char* ALLOWED_NFC_UIDS[] = { "04A1B2C3" };
   const char* ALLOWED_LF_IDS[]   = { "0A00B1C2D3" };
   ```
4. Neu flashen.

> Echte UIDs nicht ins öffentliche Repo committen.

## Flashen

```bash
pio run -t upload --upload-port /dev/cu.usbserial-0001
pio device monitor -b 115200
```

## Einstellungen in `src/main.cpp`

| Konstante | Bedeutung |
|---|---|
| `RELAY_ACTIVE_LOW` | `true`, wenn das Relais bei LOW anzieht |
| `DOOR_OPEN_MS` | wie lange die „Tür“ offen bleibt (ms) |
| `ACTIVE_BUZZER` | `true` = aktiver Buzzer, `false` = passiver Piezo |
| `BUZZER_ACTIVE_LOW` | `true`, wenn der Buzzer bei LOW tönt |
| `LF_DEBUG` | `1` = rohe RDM6300-Bytes im Monitor |

## Gehäuse

`case/`: Unterteil und Deckel schwarz, Inlays „NFC“ und „125 kHz“ weiss. Alle Renders im [Haupt-README](../README.md#referenz-terminal--958--1066-mm).

## Wichtig

- `nfc.begin()` wird absichtlich **nicht** aufgerufen. Es würde Serial1 auf GPIO9/10 legen, die beim ESP32 zum Flash gehören. Stattdessen startet die Firmware `Serial1` selbst auf den richtigen Pins und weckt den PN532 mit `wakeup()`.
- Das Terminal prüft nur die UID/ID. Diese Schwachstelle ist gewollt und soll zeigen, warum echte Zutrittssysteme mehr brauchen.
