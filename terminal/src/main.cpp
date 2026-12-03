/*
 * IIP – RFID/NFC-Projekt (HSLU)
 * Geraet:   Referenz-Terminal (Tuerleser-Nachbau)
 * Hardware: ESP32, PN532 (I2C), RDM6300, Relais, Buzzer, WS2812
 * Version:  2.1 · 12/2026
 * Doku:     terminal/README.md (Verkabelung, Karten eintragen)
 * Edukativ und defensiv – nur eigene Karten verwenden.
 * ============================================================
 *
 * NUR LESEN. Vergleicht jede gelesene Karte mit einer Allowlist:
 *   - NFC  (13,56 MHz, PN532):   UID       gegen ALLOWED_NFC_UIDS
 *   - RFID (125 kHz, RDM6300):   EM410x-ID gegen ALLOWED_LF_IDS
 *
 *   Treffer   -> LED gruen + Relais zieht an ("Tuer auf") + OK-Ton
 *   Kein Tr.  -> LED rot  + Deny-Ton
 *   Ruhe      -> LED dezent blau, wartet auf Karte
 *   Jede gelesene UID/ID geht in den Serial-Monitor zum Eintragen.
 *
 * Es wird NICHTS geschrieben/geklont - reiner Leser.
 *
 * ------------------------------------------------------------
 * VERKABELUNG:
 *   PN532 (I2C, Modul ist ab Werk auf I2C; Pins beschriftet als TXD/RXD):
 *     VCC->3V3 | GND->GND | TXD(=SDA)->GPIO25 | RXD(=SCL)->GPIO33
 *   RDM6300 (125 kHz, UART):
 *     5V->5V | GND->GND | TX->GPIO16  (SPANNUNGSTEILER 5V->3,3V ! z.B. 1k in Reihe, 2k nach GND)
 *   Relais-Modul:
 *     DC+->5V | DC- ->GND | IN->GPIO26
 *     Kontaktseite COM/NO/NC = potentialfrei (Dummy, KEINE Netzspannung)
 *   Piezo / Buzzer:
 *     Signal->GPIO27 | - ->GND
 *   RGB-LED WS2812 (1 Pixel, optional):
 *     Di->GPIO32 | 5V->5V | GND->GND
 *
 *   Strom: USB-C am ESP32.
 *
 * HINWEIS WROVER/PSRAM-Board: GPIO16 ist dann als UART-RX unbrauchbar
 *   -> RDM_RX unten auf 13 aendern und TX dorthin umstecken.
 * ============================================================
 */

#include <Arduino.h>
#include <Wire.h>
#include <string.h>
#include <Adafruit_PN532.h>
#include <Adafruit_NeoPixel.h>

// ---------- Pins ----------
#define PIN_SDA     25          // PN532 "TXD" = SDA
#define PIN_SCL     33          // PN532 "RXD" = SCL
#define RDM_RX      16          // RDM6300 TX -> hier (Spannungsteiler!). WROVER: auf 13 aendern.
#define RELAY_PIN   26
#define BUZZER_PIN  27
#define LED_DI      32
#define NUM_PIXELS  1
#define PN532_IRQ   (-1)
#define PN532_RESET (-1)

// Die meisten Relais-Module ziehen bei LOW an (active-low). Falls deins
// umgekehrt reagiert, auf false stellen.
#define RELAY_ACTIVE_LOW  true
#define DOOR_OPEN_MS      3000     // wie lange die "Tuer" offen bleibt

// true  = AKTIVER Buzzer (eigener Tongeber, nur an/aus geschaltet)
// false = PASSIVER Piezo (Ton per tone()/Frequenz)
#define ACTIVE_BUZZER     true
// true  = Buzzer toent bei LOW (invertiert) -> Ruhe = HIGH
#define BUZZER_ACTIVE_LOW true

#define LF_DEBUG 0                // 1 = rohe RDM6300-Bytes im Monitor (Diagnose)

// ============================================================
//  ERLAUBTE KARTEN  (nur lesen, nichts wird geschrieben)
//  UID/ID als Grossbuchstaben-Hex OHNE Leerzeichen eintragen.
//  Karte dranhalten, im seriellen Monitor die UID/ID ablesen,
//  und hier eintragen. Mehrere je Typ moeglich (einfach ergaenzen).
// ============================================================
const char* ALLOWED_NFC_UIDS[] = {
  "DEADBEEF",      // Platzhalter: eigene NFC-UID nur lokal eintragen
  // weitere UIDs hier als "XXXXXXXX" ergaenzen
};
const char* ALLOWED_LF_IDS[] = {
  "0000000000",    // Platzhalter: eigene 125-kHz-ID nur lokal eintragen
  // weitere IDs hier als "XXXXXXXXXX" ergaenzen
};
const int NUM_NFC = sizeof(ALLOWED_NFC_UIDS) / sizeof(ALLOWED_NFC_UIDS[0]);
const int NUM_LF  = sizeof(ALLOWED_LF_IDS)  / sizeof(ALLOWED_LF_IDS[0]);

// ---------- Objekte ----------
Adafruit_PN532    nfc(PN532_IRQ, PN532_RESET);
Adafruit_NeoPixel pixel(NUM_PIXELS, LED_DI, NEO_GRB + NEO_KHZ800);
bool pn532Ok = false;

// ---------- LED / Relais / Buzzer ----------
void setLed(uint8_t r, uint8_t g, uint8_t b) { pixel.setPixelColor(0, pixel.Color(r,g,b)); pixel.show(); }
void lockDoor()   { digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? HIGH : LOW); }   // Relais AUS (zu)
void unlockDoor() { digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? LOW  : HIGH); }  // Relais AN (auf)
inline void buzzSilent() { digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? HIGH : LOW); }
inline void buzzSound()  { digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? LOW  : HIGH); }

void buzz(uint16_t freq, uint16_t ms) {
#if ACTIVE_BUZZER
  (void)freq; buzzSound(); delay(ms); buzzSilent();
#else
  tone(BUZZER_PIN, freq, ms); delay(ms + 20); noTone(BUZZER_PIN); buzzSilent();
#endif
}
void beepOk()   { buzz(1200, 90); delay(70); buzz(1800, 140); }   // zwei kurze Piepser
void beepDeny() { buzz(300, 400); }                               // ein langer Piepser

// ---------- Helfer ----------
void uidToHex(const uint8_t* uid, uint8_t len, char* out) {
  int p = 0; for (uint8_t i=0;i<len;i++) p += sprintf(&out[p], "%02X", uid[i]); out[p]='\0';
}
int  hexVal(uint8_t c) { if (c>='0'&&c<='9') return c-'0'; c|=0x20; if (c>='a'&&c<='f') return c-'a'+10; return -1; }
bool nfcAllowed(const char* uid) { for (int i=0;i<NUM_NFC;i++) if (strcmp(uid,ALLOWED_NFC_UIDS[i])==0) return true; return false; }
bool lfAllowed(const char* id)   { for (int i=0;i<NUM_LF; i++) if (strcmp(id, ALLOWED_LF_IDS[i]) ==0) return true; return false; }

// RDM6300-Frame: 0x02 + 10 Hex (Daten) + 2 Hex (Pruefsumme) + 0x03
bool readEM410x(char* out11) {
  static uint8_t buf[12]; static int idx=0; static bool inFrame=false;
  while (Serial2.available()) {
    uint8_t b = Serial2.read();
#if LF_DEBUG
    Serial.printf("%02X ", b);
#endif
    if (b == 0x02) { inFrame=true; idx=0; continue; }
    if (!inFrame) continue;
    if (b == 0x03) {
      inFrame=false;
      if (idx == 12) {
        uint8_t data[5]; bool ok=true;
        for (int i=0;i<5&&ok;i++){ int hi=hexVal(buf[i*2]),lo=hexVal(buf[i*2+1]); if(hi<0||lo<0){ok=false;break;} data[i]=(hi<<4)|lo; }
        int chi=hexVal(buf[10]),clo=hexVal(buf[11]);
        if (ok&&chi>=0&&clo>=0){ uint8_t chk=(chi<<4)|clo,x=0; for(int i=0;i<5;i++) x^=data[i];
          if (x==chk){ for(int i=0;i<10;i++){ int v=hexVal(buf[i]); out11[i]="0123456789ABCDEF"[v<0?0:v]; } out11[10]='\0'; return true; } }
      }
      idx=0;
    } else { if (idx<12) buf[idx++]=b; else { inFrame=false; idx=0; } }
  }
  return false;
}
void flushLF() { while (Serial2.available()) Serial2.read(); }

// ---------- Zutritt ----------
void grant(const char* what, const char* code) {
  Serial.printf("  -> ZUTRITT (%s %s)\n", what, code);
  setLed(0,80,0); beepOk();
  unlockDoor(); delay(DOOR_OPEN_MS); lockDoor();
  setLed(0,0,15);                 // zurueck in Ruhe (blau)
}
void deny(const char* what, const char* code) {
  Serial.printf("  -> VERWEIGERT (%s %s)\n", what, code);
  setLed(80,0,0); beepDeny(); delay(1500);
  setLed(0,0,15);
}

// Ruhepegel der RDM6300-Leitung: UART ist im Ruhezustand HIGH.
// LOW mit Pulldown = an GPIO16 kommt nichts an (Kabel/Pin 1/Strom pruefen).
bool rdmLineHigh() {
  pinMode(RDM_RX, INPUT_PULLDOWN); delay(5);
  bool h = digitalRead(RDM_RX);
  pinMode(RDM_RX, INPUT);
  return h;
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200); delay(300);
  Serial.println(F("\n=== Terminal startet (NFC + 125 kHz, nur Lesen) ==="));

  pinMode(RELAY_PIN, OUTPUT);  lockDoor();      // sicher auf "zu"
  pinMode(BUZZER_PIN, OUTPUT); buzzSilent();    // sicher stumm
  pixel.begin(); pixel.setBrightness(60); setLed(0,0,15);   // dezentes Blau = bereit

  Wire.begin(PIN_SDA, PIN_SCL);

  // I2C-Scan: zeigt sofort, ob ueberhaupt etwas am Bus haengt.
  // PN532 meldet sich auf Adresse 0x24. Fehlt er, wird er uebersprungen
  // (sonst haengt die Adafruit-Lib ~20 s in Timeouts).
  Serial.print(F("I2C-Geraete:"));
  int found = 0; bool has24 = false;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", a); found++; if (a == 0x24) has24 = true; }
  }
  Serial.println(found ? "" : " keine");

  uint32_t ver = 0;
  if (has24) { nfc.begin(); ver = nfc.getFirmwareVersion(); }
  if (ver) { pn532Ok=true; nfc.SAMConfig(); Serial.printf("PN532 FW %d.%d\n",(ver>>16)&0xFF,(ver>>8)&0xFF); }
  else {
    Serial.println(F("FEHLER: PN532 nicht gefunden (0x24 fehlt)."));
    Serial.println(F("-> TXD/SDA->GPIO25, RXD/SCL->GPIO33, VCC->3V3, GND? Modul im I2C-Modus?"));
  }

  if (!rdmLineHigh()) Serial.println(F("WARNUNG: GPIO16 ohne Signal -> RDM6300 Pin 1 (TX), 5V, GND pruefen."));
  Serial2.begin(9600, SERIAL_8N1, RDM_RX, -1);
  Serial.printf("RDM6300 UART: RX=GPIO%d, 9600 Baud\n", RDM_RX);

  Serial.printf("Erlaubt: %d NFC-UID(s), %d LF-ID(s)\n", NUM_NFC, NUM_LF);
  Serial.println(F("Bereit. Karte ans Terminal halten..."));
  flushLF();
}

// ---------- Loop ----------
void loop() {
  // --- NFC (13,56 MHz) ---
  if (pn532Ok) {
    uint8_t uid[10], len=0;
    if (nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &len, 100)) {
      char hex[21]; uidToHex(uid, len, hex);
      Serial.printf("NFC: %s", hex);
      if (nfcAllowed(hex)) grant("NFC", hex); else deny("NFC", hex);
      delay(300);                 // nicht sofort erneut dieselbe Karte
    }
  }

  // --- RFID (125 kHz) ---
  char id[11];
  if (readEM410x(id)) {
    Serial.printf("LF : %s", id);
    if (lfAllowed(id)) grant("LF", id); else deny("LF", id);
    flushLF(); delay(300);
  }

  delay(10);
}
