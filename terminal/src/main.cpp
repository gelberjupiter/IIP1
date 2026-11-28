/*
 * IIP – RFID/NFC-Projekt (HSLU)
 * Geraet:   Referenz-Terminal (Tuerleser-Nachbau)
 * Hardware: ESP32, PN532 (UART), RDM6300, Relais, Buzzer, WS2812
 * Version:  2.0 · 11/2026
 * Doku:     terminal/README.md (Verkabelung, Karten eintragen)
 * Edukativ und defensiv – nur eigene Karten verwenden.
 */

#include <Arduino.h>
#include <string.h>
#include <PN532_HSU.h>
#include <PN532.h>
#include <Adafruit_NeoPixel.h>

#define NFC_RX     25
#define NFC_TX     33
#define RDM_RX     16
#define RELAY_PIN  26
#define BUZZER_PIN 27
#define LED_PIN    32
#define LED_COUNT  1

#define RELAY_ACTIVE_LOW  true
#define DOOR_OPEN_MS      3000
#define ACTIVE_BUZZER     true
#define BUZZER_ACTIVE_LOW true
#define LF_DEBUG          0

const char* ALLOWED_NFC_UIDS[] = {
  "DEADBEEF",
};
const char* ALLOWED_LF_IDS[] = {
  "0000000000",
};
const int NUM_NFC = sizeof(ALLOWED_NFC_UIDS) / sizeof(ALLOWED_NFC_UIDS[0]);
const int NUM_LF  = sizeof(ALLOWED_LF_IDS)  / sizeof(ALLOWED_LF_IDS[0]);

PN532_HSU         pn532hsu(Serial1);
PN532             nfc(pn532hsu);
Adafruit_NeoPixel pixel(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
bool pn532Ok = false;

void setLed(uint8_t r, uint8_t g, uint8_t b) { pixel.setPixelColor(0, pixel.Color(r,g,b)); pixel.show(); }
void lockDoor()   { digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? HIGH : LOW); }
void unlockDoor() { digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? LOW  : HIGH); }
inline void buzzSilent() { digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? HIGH : LOW); }
inline void buzzSound()  { digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? LOW  : HIGH); }

void buzz(uint16_t freq, uint16_t ms) {
#if ACTIVE_BUZZER
  (void)freq; buzzSound(); delay(ms); buzzSilent();
#else
  tone(BUZZER_PIN, freq, ms); delay(ms + 20); noTone(BUZZER_PIN); buzzSilent();
#endif
}
void beepOk()   { buzz(1200, 90); delay(70); buzz(1800, 140); }
void beepDeny() { buzz(300, 400); }

void uidToHex(const uint8_t* uid, uint8_t len, char* out) {
  int p = 0; for (uint8_t i=0;i<len;i++) p += sprintf(&out[p], "%02X", uid[i]); out[p]='\0';
}
int  hexVal(uint8_t c) { if (c>='0'&&c<='9') return c-'0'; c|=0x20; if (c>='a'&&c<='f') return c-'a'+10; return -1; }
bool nfcAllowed(const char* uid) { for (int i=0;i<NUM_NFC;i++) if (strcmp(uid,ALLOWED_NFC_UIDS[i])==0) return true; return false; }
bool lfAllowed(const char* id)   { for (int i=0;i<NUM_LF; i++) if (strcmp(id, ALLOWED_LF_IDS[i]) ==0) return true; return false; }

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

void grant(const char* what, const char* code) {
  Serial.printf("  -> ZUTRITT (%s %s)\n", what, code);
  setLed(0,80,0); beepOk();
  unlockDoor(); delay(DOOR_OPEN_MS); lockDoor();
  setLed(0,0,15);
}
void deny(const char* what, const char* code) {
  Serial.printf("  -> VERWEIGERT (%s %s)\n", what, code);
  setLed(80,0,0); beepDeny(); delay(1500);
  setLed(0,0,15);
}

bool tryPN532(bool verbose) {
  const int order[2][2] = {{NFC_RX, NFC_TX}, {NFC_TX, NFC_RX}};
  uint32_t ver = 0; int rxUsed = -1, txUsed = -1;
  for (int o = 0; o < 2 && !ver; o++) {
    Serial1.end(); delay(20);
    Serial1.begin(115200, SERIAL_8N1, order[o][0], order[o][1]);
    pn532hsu.wakeup();
    for (int t = 0; t < (verbose ? 3 : 1) && !ver; t++) { ver = nfc.getFirmwareVersion(); if (!ver) delay(120); }
    if (ver) { rxUsed = order[o][0]; txUsed = order[o][1]; }
  }
  if (ver) {
    pn532Ok = true; nfc.SAMConfig();
    Serial.printf("PN532 FW %d.%d (PN532-TXD an GPIO%d, RXD an GPIO%d)\n",
                  (int)((ver>>16)&0xFF), (int)((ver>>8)&0xFF), rxUsed, txUsed);
  } else if (verbose) {
    Serial.println(F("FEHLER: PN532 nicht gefunden (versuche alle 3 s erneut)."));
    Serial.println(F("-> DIP beide OFF (UART)? TXD/RXD an GPIO25+33 (egal wie rum), VCC->3V3, GND?"));
  }
  return pn532Ok;
}

bool rdmLineHigh() {
  pinMode(RDM_RX, INPUT_PULLDOWN); delay(5);
  bool h = digitalRead(RDM_RX);
  pinMode(RDM_RX, INPUT);
  return h;
}

void setup() {
  Serial.begin(115200); delay(300);
  Serial.println(F("\n=== Terminal startet (NFC + 125 kHz, nur Lesen) ==="));

  pinMode(RELAY_PIN, OUTPUT);  lockDoor();
  pinMode(BUZZER_PIN, OUTPUT); buzzSilent();
  pixel.begin(); pixel.setBrightness(60); setLed(0,0,15);

  tryPN532(true);

  if (!rdmLineHigh()) Serial.println(F("WARNUNG: GPIO16 ohne Signal -> RDM6300 Pin 1 (TX), 5V, GND pruefen."));
  Serial2.begin(9600, SERIAL_8N1, RDM_RX, -1);
  Serial.printf("RDM6300 UART: RX=GPIO%d, 9600 Baud\n", RDM_RX);

  Serial.printf("Erlaubt: %d NFC-UID(s), %d LF-ID(s)\n", NUM_NFC, NUM_LF);
  Serial.println(F("Bereit. Karte ans Terminal halten..."));
  flushLF();
}

void loop() {
  static uint32_t lastTry = 0;
  if (!pn532Ok && millis() - lastTry > 3000) { lastTry = millis(); tryPN532(false); }

  if (pn532Ok) {
    uint8_t uid[10], len=0;
    if (nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &len, 100)) {
      char hex[21]; uidToHex(uid, len, hex);
      Serial.printf("NFC: %s", hex);
      if (nfcAllowed(hex)) grant("NFC", hex); else deny("NFC", hex);
      delay(300);
    }
  }

  char id[11];
  if (readEM410x(id)) {
    Serial.printf("LF : %s", id);
    if (lfAllowed(id)) grant("LF", id); else deny("LF", id);
    flushLF(); delay(300);
  }

  delay(10);
}
