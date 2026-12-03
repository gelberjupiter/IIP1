/*
 * IIP – RFID/NFC-Projekt (HSLU)
 * Geraet:   Referenz-Terminal (Tuerleser-Nachbau)
 * Hardware: ESP32, PN532 (I2C), RDM6300, Relais, Buzzer, WS2812
 * Version:  3.0 · 12/2026
 * Doku:     terminal/README.md (Verkabelung, WLAN-Portal)
 * Edukativ und defensiv – nur eigene Karten verwenden.
 * ============================================================
 *
 * NUR LESEN. Vergleicht jede gelesene Karte mit einer Allowlist:
 *   - NFC  (13,56 MHz, PN532):   nur MIFARE (4-Byte-UID) gegen nfcList
 *                                NTAG/Ultralight (7-Byte-UID) wird abgewiesen
 *   - RFID (125 kHz, RDM6300):   EM410x-ID gegen lfList
 *
 * Die Allowlists werden ueber ein eigenes WLAN gepflegt: Das Terminal
 * spannt den Access-Point AP_SSID (PSK AP_PSK) auf. Nach dem Verbinden
 * oeffnet sich automatisch ein Captive-Portal, auf dem man NUR die
 * erlaubten UIDs/IDs eingeben/loeschen kann. Gespeichert im Flash (NVS).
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
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>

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
//  WLAN-ACCESS-POINT + CAPTIVE-PORTAL
//  Das Terminal spannt ein eigenes WLAN auf. Wer sich verbindet,
//  landet automatisch auf einer Seite, auf der NUR die erlaubten
//  UIDs/IDs gepflegt werden koennen (13,56 MHz NFC und 125 kHz).
//  Die Listen liegen persistent im Flash (Preferences/NVS).
// ============================================================
#define AP_SSID "IIP-Terminal"
#define AP_PSK  "12345678"        // WPA2, mind. 8 Zeichen

WebServer  server(80);
DNSServer  dnsServer;
Preferences prefs;

// Allowlists als komma-separierte Grossbuchstaben-Hex-Strings.
String nfcList;    // 13,56 MHz (PN532)
String lfList;     // 125 kHz   (RDM6300 / EM410x)

// Zuletzt gelesene Karte (fuer "Uebernehmen" im Portal).
char lastNfc[21] = "-";
char lastLf[11]  = "-";

void loadLists() {
  prefs.begin("acl", true);
  nfcList = prefs.getString("nfc", "");
  lfList  = prefs.getString("lf",  "");
  prefs.end();
}
void saveLists() {
  prefs.begin("acl", false);
  prefs.putString("nfc", nfcList);
  prefs.putString("lf",  lfList);
  prefs.end();
}

bool listContains(const String& list, const char* code) {
  int start = 0;
  while (start < (int)list.length()) {
    int c = list.indexOf(',', start);
    String tok = (c < 0) ? list.substring(start) : list.substring(start, c);
    if (tok == code) return true;
    if (c < 0) break;
    start = c + 1;
  }
  return false;
}
void addToList(String& list, const String& code) {
  if (listContains(list, code.c_str())) return;
  if (list.length()) list += ",";
  list += code;
}
void delFromList(String& list, const String& code) {
  String out; int start = 0;
  while (start <= (int)list.length()) {
    int c = list.indexOf(',', start);
    String tok = (c < 0) ? list.substring(start) : list.substring(start, c);
    if (tok.length() && tok != code) { if (out.length()) out += ","; out += tok; }
    if (c < 0) break;
    start = c + 1;
  }
  list = out;
}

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
bool nfcAllowed(const char* uid) { return listContains(nfcList, uid); }
bool lfAllowed(const char* id)   { return listContains(lfList,  id);  }

// Hex normalisieren: Trennzeichen raus, Grossbuchstaben, nur 0-9/A-F zulassen.
String normHex(const String& in) {
  String o;
  for (size_t i = 0; i < in.length(); i++) {
    char ch = in[i];
    if (ch == ' ' || ch == ':' || ch == '-') continue;
    if (ch >= 'a' && ch <= 'f') ch -= 32;
    if ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F')) o += ch;
    else return "";                 // ungueltiges Zeichen
  }
  return o;
}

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

// ---------- Captive-Portal / Web ----------
String renderList(const String& list, const char* type) {
  String s; int start = 0; bool any = false;
  while (start < (int)list.length()) {
    int c = list.indexOf(',', start);
    String tok = (c < 0) ? list.substring(start) : list.substring(start, c);
    if (tok.length()) {
      any = true;
      s += "<li><code>" + tok + "</code>"
           "<a class=del href=\"/del?type=" + type + "&code=" + tok + "\">x</a></li>";
    }
    if (c < 0) break;
    start = c + 1;
  }
  if (!any) s = "<li class=empty>&mdash; keine &mdash;</li>";
  return "<ul>" + s + "</ul>";
}

String section(const char* title, const char* sub, const char* type,
               const String& list, const char* last) {
  String s = "<section><h2>" + String(title) + "</h2><p class=sub>" + sub + "</p>";
  s += renderList(list, type);
  s += "<form action=/add method=get>"
       "<input type=hidden name=type value=" + String(type) + ">"
       "<input name=code placeholder=\"UID / ID in Hex\" autocapitalize=characters "
       "autocomplete=off spellcheck=false>"
       "<button type=submit>hinzufuegen</button></form>";
  if (last && strcmp(last, "-") != 0) {
    s += "<p class=last>Zuletzt gelesen: <code>" + String(last) + "</code> "
         "<a class=add href=\"/add?type=" + String(type) + "&code=" + String(last) + "\">uebernehmen</a></p>";
  }
  s += "</section>";
  return s;
}

void handleRoot() {
  String html =
    "<!doctype html><html lang=de><head><meta charset=utf-8>"
    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
    "<title>HSLU IIP - Terminal</title><style>"
    "*{box-sizing:border-box}body{margin:0;font-family:system-ui,sans-serif;"
    "background:#0b0f14;color:#e6edf3;padding:18px;max-width:560px;margin:auto}"
    "h1{font-size:20px;margin:.2em 0}h2{font-size:16px;margin:.2em 0}"
    ".sub{color:#8b949e;font-size:12px;margin:.1em 0 .6em}"
    "section{background:#11161d;border:1px solid #222b36;border-radius:12px;padding:14px;margin:14px 0}"
    "ul{list-style:none;padding:0;margin:0 0 10px}li{display:flex;justify-content:space-between;"
    "align-items:center;padding:6px 8px;border-radius:8px;background:#0b0f14;margin:4px 0}"
    "li.empty{color:#6e7681;justify-content:center;background:none}"
    "code{font-family:ui-monospace,monospace;color:#58d6c8}"
    "a.del{color:#f0776c;text-decoration:none;font-weight:700;padding:0 8px}"
    "a.add{color:#3fb950;text-decoration:none;font-weight:600}"
    "form{display:flex;gap:8px;margin-top:6px}input{flex:1;padding:10px;border-radius:8px;"
    "border:1px solid #30363d;background:#0b0f14;color:#e6edf3;font-family:ui-monospace,monospace}"
    "button{padding:10px 14px;border:0;border-radius:8px;background:#1f6feb;color:#fff;font-weight:600}"
    ".last{font-size:13px;color:#8b949e;margin:8px 0 0}"
    ".foot{color:#6e7681;font-size:12px;text-align:center;margin-top:16px}"
    "</style></head><body>"
    "<h1>HSLU IIP &ndash; Terminal</h1>"
    "<p class=sub>Erlaubte Karten verwalten. Treffer &rarr; Tuer auf, LED gruen.</p>";
  html += section("NFC &middot; 13,56 MHz", "nur MIFARE &middot; 4-Byte-UID (8 Hex-Zeichen)", "nfc", nfcList, lastNfc);
  html += section("RFID &middot; 125 kHz", "EM410x-ID als Hex (10 Zeichen)", "lf", lfList, lastLf);
  html += "<p class=foot>Nur eigene Karten verwenden.</p></body></html>";
  server.send(200, "text/html", html);
}

void redirectHome() { server.sendHeader("Location", "/"); server.send(303, "text/plain", ""); }

void handleAdd() {
  String type = server.arg("type");
  String code = normHex(server.arg("code"));
  if ((type == "nfc" || type == "lf") && code.length() >= 4 && code.length() <= 20 && code.length() % 2 == 0) {
    if (type == "nfc") addToList(nfcList, code); else addToList(lfList, code);
    saveLists();
    Serial.printf("Portal: %s-Karte erlaubt: %s\n", type.c_str(), code.c_str());
  }
  redirectHome();
}

void handleDel() {
  String type = server.arg("type");
  String code = server.arg("code"); code.toUpperCase();
  if (type == "nfc") delFromList(nfcList, code); else if (type == "lf") delFromList(lfList, code);
  saveLists();
  Serial.printf("Portal: %s-Karte entfernt: %s\n", type.c_str(), code.c_str());
  redirectHome();
}

// Jede unbekannte Anfrage auf die Portalseite umleiten -> OS zeigt den Splash.
void handleCaptive() { server.sendHeader("Location", "http://192.168.4.1/"); server.send(302, "text/plain", ""); }

void startPortal() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PSK);
  IPAddress ip = WiFi.softAPIP();
  dnsServer.start(53, "*", ip);          // alle DNS-Anfragen auf das Terminal
  server.on("/", handleRoot);
  server.on("/add", handleAdd);
  server.on("/del", handleDel);
  server.onNotFound(handleCaptive);
  server.begin();
  Serial.printf("WLAN-AP '%s' (PSK '%s') aktiv, Portal: http://%s/\n", AP_SSID, AP_PSK, ip.toString().c_str());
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

  loadLists();
  startPortal();
  Serial.printf("Erlaubt: NFC=[%s]  LF=[%s]\n", nfcList.c_str(), lfList.c_str());
  Serial.println(F("Bereit. Karte ans Terminal halten..."));
  flushLF();
}

// ---------- Loop ----------
void loop() {
  // Captive-Portal bedienen (DNS + Webserver)
  dnsServer.processNextRequest();
  server.handleClient();

  // --- NFC (13,56 MHz) --- nur MIFARE (4-Byte-UID), KEIN NTAG/Ultralight
  if (pn532Ok) {
    uint8_t uid[10], len=0;
    if (nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &len, 100)) {
      char hex[21]; uidToHex(uid, len, hex);
      Serial.printf("NFC: %s", hex);
      if (len != 4) {             // 7-Byte-UID = NTAG/Ultralight -> nicht unterstuetzt
        Serial.print(F(" (kein MIFARE, abgewiesen)"));
        deny("NFC", hex);
      } else {
        strncpy(lastNfc, hex, sizeof(lastNfc)); lastNfc[sizeof(lastNfc)-1]=0;
        if (nfcAllowed(hex)) grant("NFC", hex); else deny("NFC", hex);
      }
      delay(300);                 // nicht sofort erneut dieselbe Karte
    }
  }

  // --- RFID (125 kHz) ---
  char id[11];
  if (readEM410x(id)) {
    strncpy(lastLf, id, sizeof(lastLf)); lastLf[sizeof(lastLf)-1]=0;
    Serial.printf("LF : %s", id);
    if (lfAllowed(id)) grant("LF", id); else deny("LF", id);
    flushLF(); delay(300);
  }

  delay(5);
}
