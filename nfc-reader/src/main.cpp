/*
 * IIP – RFID/NFC-Projekt (HSLU)
 * Geraet:   NFC-Reader
 * Hardware: ESP32-WROOM-32E, PN532 (UART), ST7735S, Drehencoder, WS2812
 * Version:  2.1 · 12/2026
 * Doku:     nfc-reader/README.md (Verkabelung, Bedienung)
 * Edukativ und defensiv – nur eigene Karten verwenden.
 */

#include <Arduino.h>
#include <SPI.h>
#include <LittleFS.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <Adafruit_NeoPixel.h>
#include <PN532_HSU.h>
#include <PN532.h>

#define TFT_SCLK 18
#define TFT_MOSI 23
#define TFT_MISO 19
#define TFT_CS   5
#define TFT_DC   16
#define TFT_RST  17
#define TFT_BLK  4
#define TFT_INIT INITR_BLACKTAB
#define TFT_ROTATION 3          // Querformat, 180 Grad gedreht (vorher 1)

#define NFC_RX    26
#define NFC_TX    13
#define LED_PIN   27
#define LED_COUNT 1
#define ENC_A     32
#define ENC_B     33
#define ENC_SW    25

#define ENC_DIR   1
#define ENC_STEPS 4

Adafruit_ST7735   tft(TFT_CS, TFT_DC, TFT_RST);
Adafruit_NeoPixel pixel(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
PN532_HSU         pn532hsu(Serial2);
PN532             nfc(pn532hsu);

bool     nfcOk = false;
uint32_t nfcVer = 0;

#define C_BG     ST77XX_BLACK
#define C_TEXT   ST77XX_WHITE
uint16_t C_HEAD, C_SEL, C_GREY, C_OK, C_ERR;

enum CardType : uint8_t { T_UNKNOWN, T_CLASSIC, T_UL, T_N213, T_N215, T_N216, T_CLASSIC4K };

#define MAX_DATA  1024
#define MAX_SLOTS 30
#define REC_MAGIC 0x4E464331UL

struct CardRec {
  uint32_t magic;
  char     name[12];
  uint8_t  type;
  uint8_t  uidLen;
  uint8_t  uid[7];
  uint8_t  sak;
  uint16_t len;
  uint16_t okMask;
  uint8_t  data[MAX_DATA];
};

CardRec cur;
CardRec sel;
int     selSlot = -1;

const char* typeName(uint8_t t) {
  switch (t) {
    case T_CLASSIC:   return "MIFARE Classic 1K";
    case T_CLASSIC4K: return "MIFARE Classic 4K";
    case T_UL:        return "MIFARE Ultralight";
    case T_N213:      return "NTAG213";
    case T_N215:      return "NTAG215";
    case T_N216:      return "NTAG216";
    default:          return "Unbekannt";
  }
}
bool isNtagLike(uint8_t t) { return t == T_UL || t == T_N213 || t == T_N215 || t == T_N216; }
int totalPages(uint8_t t) {
  switch (t) { case T_UL: return 16; case T_N213: return 45; case T_N215: return 135; case T_N216: return 231; default: return 0; }
}
int lastUserPage(uint8_t t) {
  switch (t) { case T_UL: return 15; case T_N213: return 39; case T_N215: return 129; case T_N216: return 225; default: return 0; }
}

void uidHex(const uint8_t* uid, uint8_t n, char* out, bool spaces) {
  int p = 0;
  for (uint8_t i = 0; i < n; i++) p += sprintf(&out[p], spaces && i ? " %02X" : "%02X", uid[i]);
  out[p] = '\0';
}

void setLed(uint8_t r, uint8_t g, uint8_t b) { pixel.setPixelColor(0, pixel.Color(r, g, b)); pixel.show(); }
void ledIdle()  { setLed(0, 0, 12); }
void ledWait()  { setLed(20, 12, 0); }
void ledOk()    { setLed(0, 70, 0); }
void ledErr()   { setLed(70, 0, 0); }

volatile int32_t encRaw = 0;
volatile uint8_t encState = 0;
const int8_t ENC_TBL[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};

void IRAM_ATTR encISR() {
  uint8_t s = (digitalRead(ENC_A) << 1) | digitalRead(ENC_B);
  encState = ((encState << 2) | s) & 0x0F;
  encRaw += ENC_TBL[encState];
}

int encDelta() {
  static int32_t last = 0;
  int32_t r = encRaw;
  int32_t d = (r - last) / ENC_STEPS;
  last += d * ENC_STEPS;
  return d * ENC_DIR;
}

int btnIdle = HIGH;
enum BtnEv { B_NONE, B_CLICK, B_LONG };
BtnEv pollButton() {
  static bool down = false, longFired = false;
  static uint32_t t0 = 0, lastChange = 0;
  bool pressed = digitalRead(ENC_SW) != btnIdle;
  uint32_t now = millis();
  if (pressed != down && now - lastChange > 25) {
    lastChange = now;
    down = pressed;
    if (down) { t0 = now; longFired = false; }
    else if (!longFired) return B_CLICK;
  }
  if (down && !longFired && now - t0 > 700) { longFired = true; return B_LONG; }
  return B_NONE;
}

void slotPath(int i, char* p) { sprintf(p, "/k%02d.bin", i); }

uint32_t slotMask = 0;
void scanSlots() {
  slotMask = 0;
  File root = LittleFS.open("/");
  if (!root) return;
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    int i; const char* nm = f.name(); if (nm[0] == '/') nm++;
    if (sscanf(nm, "k%02d.bin", &i) == 1 && i >= 0 && i < MAX_SLOTS) slotMask |= (1UL << i);
  }
}
bool slotUsed(int i) { return slotMask & (1UL << i); }

bool loadSlot(int i, CardRec& r) {
  char p[16]; slotPath(i, p);
  File f = LittleFS.open(p, "r");
  if (!f) return false;
  size_t n = f.read((uint8_t*)&r, sizeof(r));
  f.close();
  return n == sizeof(r) && r.magic == REC_MAGIC;
}

int saveCard(CardRec& r) {
  for (int i = 0; i < MAX_SLOTS; i++) {
    if (slotUsed(i)) continue;
    snprintf(r.name, sizeof(r.name), "Karte %02d", i + 1);
    r.magic = REC_MAGIC;
    char p[16]; slotPath(i, p);
    File f = LittleFS.open(p, "w");
    if (!f) return -1;
    size_t n = f.write((uint8_t*)&r, sizeof(r));
    f.close();
    if (n != sizeof(r)) return -1;
    slotMask |= (1UL << i);
    return i;
  }
  return -2;
}

void deleteSlot(int i) { char p[16]; slotPath(i, p); LittleFS.remove(p); slotMask &= ~(1UL << i); }

int countSlots() { int n = 0; for (int i = 0; i < MAX_SLOTS; i++) if (slotUsed(i)) n++; return n; }

uint8_t KEYS[][6] = {
  {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
  {0xA0,0xA1,0xA2,0xA3,0xA4,0xA5},
  {0xD3,0xF7,0xD3,0xF7,0xD3,0xF7},
};
const int NKEYS = sizeof(KEYS) / 6;

bool detectCard(uint8_t* uid, uint8_t* n, uint16_t timeout) {
  return nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, n, timeout);
}

bool reselect(const uint8_t* uid, uint8_t n) {
  uint8_t u[7], l = 0;
  if (!detectCard(u, &l, 150)) return false;
  return l == n && memcmp(u, uid, n) == 0;
}

bool ntagRead16(uint8_t page, uint8_t* out) {
  uint8_t cmd[2] = {0x30, page};
  uint8_t resp[40]; uint8_t rl = sizeof(resp);
  if (!nfc.inDataExchange(cmd, 2, resp, &rl) || rl < 16) return false;
  memcpy(out, resp, 16);
  return true;
}

bool ntagWrite4(uint8_t page, const uint8_t* d) {
  uint8_t cmd[6] = {0xA2, page, d[0], d[1], d[2], d[3]};
  uint8_t resp[16]; uint8_t rl = sizeof(resp);
  return nfc.inDataExchange(cmd, 6, resp, &rl);
}

uint8_t ntagDetectType(const uint8_t* uid, uint8_t n) {
  uint8_t cmd[1] = {0x60};
  uint8_t resp[24]; uint8_t rl = sizeof(resp);
  if (nfc.inDataExchange(cmd, 1, resp, &rl) && rl >= 8) {
    switch (resp[6]) {
      case 0x0F: return T_N213;
      case 0x11: return T_N215;
      case 0x13: return T_N216;
    }
  }
  reselect(uid, n);
  return T_UL;
}

bool classicAuthSector(const uint8_t* uid, uint8_t n, int sector) {
  for (int k = 0; k < NKEYS; k++) {
    if (nfc.mifareclassic_AuthenticateBlock((uint8_t*)uid, n, sector * 4, 0, KEYS[k])) return true;
    if (!reselect(uid, n)) return false;
  }
  return false;
}

int readCard(CardRec& r, const uint8_t* uid, uint8_t n) {
  memset(&r, 0, sizeof(r));
  r.uidLen = n; memcpy(r.uid, uid, n);
  r.sak = nfc.lastSAK;

  if (r.sak == 0x08 || r.sak == 0x09 || r.sak == 0x88) r.type = T_CLASSIC;
  else if (r.sak == 0x18)                              r.type = T_CLASSIC4K;
  else if (r.sak == 0x00 && n == 7)                    r.type = ntagDetectType(uid, n);
  else                                                 r.type = T_UNKNOWN;

  int got = 0;
  if (r.type == T_CLASSIC) {
    r.len = 1024;
    for (int s = 0; s < 16; s++) {
      if (!classicAuthSector(uid, n, s)) { reselect(uid, n); continue; }
      bool ok = true;
      for (int b = 0; b < 4; b++)
        if (!nfc.mifareclassic_ReadDataBlock(s * 4 + b, &r.data[(s * 4 + b) * 16])) ok = false;
      if (ok) { r.okMask |= (1 << s); got += 64; }
    }
  } else if (isNtagLike(r.type)) {
    int pages = totalPages(r.type);
    r.len = pages * 4;
    uint8_t buf[16];
    for (int p = 0; p < pages; p += 4) {
      if (!ntagRead16(p, buf)) break;
      int cnt = min(4, pages - p);
      memcpy(&r.data[p * 4], buf, cnt * 4);
      got += cnt * 4;
    }
  }
  return got;
}

int writeCard(const CardRec& src, const uint8_t* uid, uint8_t n, uint8_t dstType) {
  if (src.type == T_CLASSIC) {
    if (dstType != T_CLASSIC) return -1;
    int w = 0;
    for (int s = 0; s < 16; s++) {
      if (!(src.okMask & (1 << s))) continue;
      if (!classicAuthSector(uid, n, s)) { reselect(uid, n); continue; }
      for (int b = 0; b < 3; b++) {
        if (s == 0 && b == 0) continue;
        int blk = s * 4 + b;
        if (nfc.mifareclassic_WriteDataBlock(blk, (uint8_t*)&src.data[blk * 16])) w++;
      }
    }
    return w;
  }
  if (isNtagLike(src.type)) {
    if (!isNtagLike(dstType)) return -1;
    int last = lastUserPage(src.type);
    if (lastUserPage(dstType) < last) return -2;
    int w = 0;
    for (int p = 4; p <= last; p++) if (ntagWrite4(p, &src.data[p * 4])) w++;
    return w;
  }
  return -3;
}

int writeNdefText(const char* text, uint8_t dstType) {
  if (!isNtagLike(dstType)) return -1;
  uint8_t tl = strlen(text);
  uint8_t plen = 3 + tl;
  uint8_t rlen = 4 + plen;
  uint8_t buf[200]; int k = 0;
  buf[k++] = 0x03; buf[k++] = rlen;
  buf[k++] = 0xD1; buf[k++] = 0x01; buf[k++] = plen; buf[k++] = 'T';
  buf[k++] = 0x02; buf[k++] = 'd'; buf[k++] = 'e';
  memcpy(&buf[k], text, tl); k += tl;
  buf[k++] = 0xFE;
  while (k % 4) buf[k++] = 0x00;
  int pages = k / 4;
  if (4 + pages - 1 > lastUserPage(dstType)) return -2;
  for (int i = 0; i < pages; i++) if (!ntagWrite4(4 + i, &buf[i * 4])) return -3;
  return pages;
}

enum Screen { S_MAIN, S_READ_WAIT, S_READ_RESULT, S_LIST, S_CARD, S_DUMP, S_WRITE_WAIT,
              S_DEL_CONFIRM, S_TEXT_EDIT, S_TEXT_WAIT, S_MANUAL_TYPE, S_MANUAL_EDIT,
              S_MSG, S_INFO };

Screen scr = S_MAIN;
bool   dirty = true;
int    cursor = 0, scroll = 0;

Screen msgNext = S_MAIN;
char   msgTitle[24], msgLine1[28], msgLine2[28];
bool   msgOk = true;

const CardRec* dumpRec = nullptr;
Screen dumpBack = S_MAIN;
int    dumpRow = 0;

char   textBuf[33] = "";
int    charIdx = 1;
const char CHARSET[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,-_!?:/@#";
const int  NCHARS = sizeof(CHARSET) - 1;

#define IDX_DEL (NCHARS)
#define IDX_OK  (NCHARS + 1)

// Manuelle ID-Eingabe (wie auf dem Raspberry Pi)
const char HEXSET[] = "0123456789ABCDEF";
const int  NHEX = 16;
#define HIDX_DEL (NHEX)
#define HIDX_OK  (NHEX + 1)
int     hexIdx = 0;
uint8_t manualType = T_CLASSIC;   // Zieltyp der manuell eingegebenen Karte
uint8_t manualUidLen = 4;         // UID-Laenge in Bytes

int hexToBytes(const char* s, uint8_t* out, int maxBytes) {
  int len = strlen(s);
  if (len == 0 || len % 2) return -1;
  int nb = len / 2;
  if (nb > maxBytes) return -1;
  for (int i = 0; i < nb; i++) {
    char buf[3] = {s[i * 2], s[i * 2 + 1], 0};
    out[i] = (uint8_t)strtol(buf, nullptr, 16);
  }
  return nb;
}

int listSlots[MAX_SLOTS]; int listCount = 0;

void go(Screen s) { scr = s; cursor = 0; scroll = 0; dirty = true; }

void showMsg(const char* t, const char* l1, const char* l2, bool ok, Screen next) {
  strncpy(msgTitle, t, sizeof(msgTitle) - 1); msgTitle[sizeof(msgTitle) - 1] = 0;
  strncpy(msgLine1, l1, sizeof(msgLine1) - 1); msgLine1[sizeof(msgLine1) - 1] = 0;
  strncpy(msgLine2, l2, sizeof(msgLine2) - 1); msgLine2[sizeof(msgLine2) - 1] = 0;
  msgOk = ok; msgNext = next;
  ok ? ledOk() : ledErr();
  Serial.printf("[%s] %s %s\n", t, l1, l2);
  go(S_MSG);
}

void header(const char* t, uint16_t color = 0) {
  tft.fillScreen(C_BG);
  tft.fillRect(0, 0, 160, 16, color ? color : C_HEAD);
  tft.setTextSize(1); tft.setTextColor(C_TEXT);
  tft.setCursor(4, 4); tft.print(t);
}

void footer(const char* t) {
  tft.setTextSize(1); tft.setTextColor(C_GREY);
  tft.setCursor(4, 118); tft.print(t);
}

void drawMenu(const char* const* items, int n, int y0, int vis) {
  if (cursor < scroll) scroll = cursor;
  if (cursor >= scroll + vis) scroll = cursor - vis + 1;
  tft.setTextSize(1);
  for (int i = 0; i < vis && scroll + i < n; i++) {
    int idx = scroll + i, y = y0 + i * 14;
    bool s = idx == cursor;
    if (s) tft.fillRect(0, y - 2, 160, 13, C_SEL);
    tft.setTextColor(s ? ST77XX_BLACK : C_TEXT);
    tft.setCursor(8, y); tft.print(s ? "> " : "  "); tft.print(items[idx]);
  }
  if (scroll > 0)           { tft.setTextColor(C_GREY); tft.setCursor(152, y0); tft.print("^"); }
  if (scroll + vis < n)     { tft.setTextColor(C_GREY); tft.setCursor(152, y0 + (vis - 1) * 14); tft.print("v"); }
}

int moveCursor(int n) {
  int d = encDelta();
  if (d && n > 0) {
    cursor = constrain(cursor + d, 0, n - 1);
    dirty = true;
  }
  return d;
}

const char* MAIN_ITEMS[] = {"Karte lesen", "ID manuell eingeben", "Gespeicherte Karten",
                            "Text auf Tag schreiben", "Info"};

void scrMain(BtnEv b) {
  moveCursor(5);
  if (dirty) {
    header("NFC READER");
    drawMenu(MAIN_ITEMS, 5, 24, 6);
    footer(nfcOk ? "Drehen + Klicken" : "PN532 nicht gefunden!");
    dirty = false;
  }
  if (b == B_CLICK) {
    switch (cursor) {
      case 0: go(S_READ_WAIT); break;
      case 1: go(S_MANUAL_TYPE); break;
      case 2: go(S_LIST); break;
      case 3: textBuf[0] = 0; charIdx = 1; go(S_TEXT_EDIT); break;
      case 4: go(S_INFO); break;
    }
  }
}

void drawWait(const char* title, const char* l1, const char* l2) {
  header(title);
  tft.setTextColor(C_TEXT); tft.setTextSize(1);
  tft.setCursor(8, 44); tft.print(l1);
  tft.setTextColor(C_GREY);
  tft.setCursor(8, 60); tft.print(l2);
  footer("Lang druecken = zurueck");
  ledWait();
}

void scrReadWait(BtnEv b) {
  if (dirty) { drawWait("KARTE LESEN", "Karte dranhalten...", ""); dirty = false; }
  if (b == B_LONG) { ledIdle(); go(S_MAIN); return; }
  if (!nfcOk) { showMsg("FEHLER", "PN532 nicht gefunden", "Verkabelung pruefen", false, S_MAIN); return; }
  uint8_t uid[7], n = 0;
  if (!detectCard(uid, &n, 100)) return;

  tft.setTextColor(ST77XX_YELLOW); tft.setCursor(8, 76); tft.print("Lese Inhalt...");
  int got = readCard(cur, uid, n);
  char h[24]; uidHex(cur.uid, cur.uidLen, h, false);
  Serial.printf("Gelesen: UID %s, %s, SAK %02X, %d Bytes\n", h, typeName(cur.type), cur.sak, got);
  ledOk();
  go(S_READ_RESULT);
}

const char* RESULT_ITEMS[] = {"Speichern", "Inhalt ansehen", "Zurueck"};

void drawCardInfo(const CardRec& r, int y) {
  char h[24]; uidHex(r.uid, r.uidLen, h, true);
  tft.setTextSize(1);
  tft.setTextColor(C_GREY);   tft.setCursor(4, y);      tft.print("UID");
  tft.setTextColor(ST77XX_YELLOW); tft.setCursor(28, y); tft.print(h);
  tft.setTextColor(C_GREY);   tft.setCursor(4, y + 12); tft.print("Typ");
  tft.setTextColor(C_TEXT);   tft.setCursor(28, y + 12); tft.print(typeName(r.type));
  tft.setTextColor(C_GREY);   tft.setCursor(4, y + 24);
  if (r.type == T_CLASSIC) {
    int s = 0; for (int i = 0; i < 16; i++) if (r.okMask & (1 << i)) s++;
    tft.printf("Sektoren gelesen: %d/16", s);
  } else if (r.len) tft.printf("Daten: %d Bytes", r.len);
  else              tft.print("Nur UID (Typ ohne Dump)");
}

void scrReadResult(BtnEv b) {
  moveCursor(3);
  if (dirty) {
    header("KARTE GELESEN", C_OK);
    drawCardInfo(cur, 22);
    drawMenu(RESULT_ITEMS, 3, 66, 3);
    dirty = false;
  }
  if (b == B_LONG) { ledIdle(); go(S_MAIN); return; }
  if (b != B_CLICK) return;
  if (cursor == 0) {
    int s = saveCard(cur);
    if (s >= 0) { char l[28]; snprintf(l, sizeof(l), "als \"%s\"", cur.name); showMsg("GESPEICHERT", "Karte gespeichert", l, true, S_MAIN); }
    else showMsg("FEHLER", s == -2 ? "Speicher voll (30)" : "Schreibfehler Flash", "", false, S_READ_RESULT);
  } else if (cursor == 1) {
    dumpRec = &cur; dumpBack = S_READ_RESULT; dumpRow = 0; go(S_DUMP);
  } else { ledIdle(); go(S_MAIN); }
}

char listLabels[MAX_SLOTS + 1][26];
const char* listItems[MAX_SLOTS + 1];

void buildList() {
  listCount = 0;
  strcpy(listLabels[0], "< Zurueck"); listItems[0] = listLabels[0];
  CardRec* tmp = &sel;
  for (int i = 0; i < MAX_SLOTS; i++) {
    if (!slotUsed(i) || !loadSlot(i, *tmp)) continue;
    char h[16]; uidHex(tmp->uid, min<uint8_t>(tmp->uidLen, 4), h, false);
    snprintf(listLabels[listCount + 1], 26, "%s %s", tmp->name, h);
    listItems[listCount + 1] = listLabels[listCount + 1];
    listSlots[listCount++] = i;
  }
}

void scrList(BtnEv b) {
  static bool built = false;
  if (dirty && !built) { buildList(); built = true; }
  moveCursor(listCount + 1);
  if (dirty) {
    header("GESPEICHERTE KARTEN");
    if (listCount == 0) {
      tft.setTextColor(C_GREY); tft.setCursor(8, 50); tft.print("Noch keine Karten.");
      footer("Klick = zurueck");
    } else {
      drawMenu(listItems, listCount + 1, 24, 6);
      footer("Lang druecken = zurueck");
    }
    dirty = false;
  }
  if (b == B_LONG || (b == B_CLICK && (cursor == 0 || listCount == 0))) { built = false; go(S_MAIN); return; }
  if (b == B_CLICK) {
    selSlot = listSlots[cursor - 1];
    built = false;
    if (loadSlot(selSlot, sel)) go(S_CARD);
    else showMsg("FEHLER", "Datei defekt", "", false, S_MAIN);
  }
}

const char* CARD_ITEMS[] = {"Inhalt ansehen", "Auf Karte schreiben", "Loeschen", "Zurueck"};

void scrCard(BtnEv b) {
  moveCursor(4);
  if (dirty) {
    header(sel.name);
    drawCardInfo(sel, 22);
    drawMenu(CARD_ITEMS, 4, 64, 4);
    dirty = false;
  }
  if (b == B_LONG) { go(S_LIST); return; }
  if (b != B_CLICK) return;
  switch (cursor) {
    case 0: dumpRec = &sel; dumpBack = S_CARD; dumpRow = 0; go(S_DUMP); break;
    case 1:
      if (sel.type == T_CLASSIC || isNtagLike(sel.type)) go(S_WRITE_WAIT);
      else showMsg("NICHT MOEGLICH", "Fuer diesen Kartentyp", "gibt es keine Daten", false, S_CARD);
      break;
    case 2: go(S_DEL_CONFIRM); break;
    case 3: go(S_LIST); break;
  }
}

void scrDump(BtnEv b) {
  const CardRec& r = *dumpRec;
  int rows = (r.len + 7) / 8;
  int d = encDelta();
  if (d) { dumpRow = constrain(dumpRow + d * 2, 0, max(0, rows - 10)); dirty = true; }
  if (dirty) {
    header("INHALT (HEX)");
    tft.setTextSize(1);
    if (rows == 0) { tft.setTextColor(C_GREY); tft.setCursor(8, 50); tft.print("Keine Daten."); }
    for (int i = 0; i < 10 && dumpRow + i < rows; i++) {
      int off = (dumpRow + i) * 8, y = 19 + i * 10;
      bool unread = (r.type == T_CLASSIC) && !(r.okMask & (1 << (off / 64)));
      tft.setTextColor(C_GREY); tft.setCursor(0, y); tft.printf("%03X", off);
      tft.setTextColor(unread ? C_ERR : C_TEXT);
      for (int k = 0; k < 8 && off + k < r.len; k++) {
        tft.setCursor(22 + k * 17, y);
        if (unread) tft.print("--"); else tft.printf("%02X", r.data[off + k]);
      }
    }
    dirty = false;
  }
  if (b != B_NONE) { scr = dumpBack; cursor = 0; scroll = 0; dirty = true; }
}

void scrWriteWait(BtnEv b) {
  if (dirty) {
    char l2[28]; snprintf(l2, sizeof(l2), "Typ: %s", typeName(sel.type));
    drawWait("AUF KARTE SCHREIBEN", "Zielkarte dranhalten...", l2);
    dirty = false;
  }
  if (b == B_LONG) { ledIdle(); go(S_CARD); return; }
  uint8_t uid[7], n = 0;
  if (!detectCard(uid, &n, 100)) return;

  uint8_t sak = nfc.lastSAK, dstType = T_UNKNOWN;
  if (sak == 0x08 || sak == 0x09 || sak == 0x88) dstType = T_CLASSIC;
  else if (sak == 0x00 && n == 7) dstType = ntagDetectType(uid, n);

  tft.setTextColor(ST77XX_YELLOW); tft.setCursor(8, 76); tft.print("Schreibe...");
  int w = writeCard(sel, uid, n, dstType);
  char l1[28];
  if (w > 0) {
    snprintf(l1, sizeof(l1), "%d %s geschrieben", w, sel.type == T_CLASSIC ? "Bloecke" : "Pages");
    showMsg("FERTIG", l1, "Karte entfernen", true, S_CARD);
  } else if (w == -1) showMsg("FALSCHER TYP", "Ziel ist", typeName(dstType), false, S_CARD);
  else if (w == -2)   showMsg("ZU KLEIN", "Zielkarte hat zu", "wenig Speicher", false, S_CARD);
  else                showMsg("FEHLER", "Nichts geschrieben", "(Schluessel/Sperre?)", false, S_CARD);
}

const char* YESNO[] = {"Nein", "Ja, loeschen"};

void scrDelConfirm(BtnEv b) {
  moveCursor(2);
  if (dirty) {
    header("LOESCHEN?", C_ERR);
    tft.setTextColor(C_TEXT); tft.setCursor(8, 30); tft.printf("%s wirklich", sel.name);
    tft.setCursor(8, 42); tft.print("loeschen?");
    drawMenu(YESNO, 2, 70, 2);
    dirty = false;
  }
  if (b == B_LONG || (b == B_CLICK && cursor == 0)) { go(S_CARD); return; }
  if (b == B_CLICK) { deleteSlot(selSlot); showMsg("GELOESCHT", sel.name, "wurde geloescht", true, S_LIST); }
}

void scrTextEdit(BtnEv b) {
  int d = encDelta();
  if (d) { charIdx = (charIdx + d) % (NCHARS + 2); if (charIdx < 0) charIdx += NCHARS + 2; dirty = true; }
  if (dirty) {
    header("TEXT EINGEBEN");
    tft.drawRect(4, 22, 152, 26, C_GREY);
    tft.setTextColor(C_TEXT); tft.setTextSize(1);
    int len = strlen(textBuf);
    tft.setCursor(8, 26); tft.print(len > 24 ? textBuf + (len - 24) : textBuf);
    tft.setTextColor(C_GREY); tft.setCursor(8, 37); tft.printf("%d/32 Zeichen", len);

    for (int o = -3; o <= 3; o++) {
      int i = ((charIdx + o) % (NCHARS + 2) + NCHARS + 2) % (NCHARS + 2);
      int x = 80 + o * 20 - (o == 0 ? 9 : 3);
      tft.setTextSize(o == 0 ? 3 : 1);
      tft.setTextColor(o == 0 ? ST77XX_YELLOW : C_GREY);
      tft.setCursor(o == 0 && i >= NCHARS ? 56 : x, o == 0 ? 60 : 68);
      if (i == IDX_DEL)      tft.print(o == 0 ? "DEL" : "<");
      else if (i == IDX_OK)  tft.print(o == 0 ? "OK" : "#");
      else if (CHARSET[i] == ' ') tft.print(o == 0 ? "_" : "_");
      else tft.print(CHARSET[i]);
    }
    tft.setTextSize(1);
    footer("Klick=Zeichen  Lang=Abbruch");
    dirty = false;
  }
  if (b == B_LONG) { go(S_MAIN); return; }
  if (b == B_CLICK) {
    int len = strlen(textBuf);
    if (charIdx == IDX_DEL) { if (len) textBuf[len - 1] = 0; }
    else if (charIdx == IDX_OK) {
      if (len == 0) { showMsg("LEER", "Bitte zuerst Text", "eingeben", false, S_TEXT_EDIT); return; }
      go(S_TEXT_WAIT); return;
    }
    else if (len < 32) { textBuf[len] = CHARSET[charIdx]; textBuf[len + 1] = 0; }
    dirty = true;
  }
}

void scrTextWait(BtnEv b) {
  if (dirty) { drawWait("TEXT SCHREIBEN", "NTAG dranhalten...", textBuf); dirty = false; }
  if (b == B_LONG) { ledIdle(); go(S_TEXT_EDIT); return; }
  uint8_t uid[7], n = 0;
  if (!detectCard(uid, &n, 100)) return;
  uint8_t dstType = (nfc.lastSAK == 0x00 && n == 7) ? ntagDetectType(uid, n) : T_UNKNOWN;
  int r = writeNdefText(textBuf, dstType);
  if (r > 0)        showMsg("FERTIG", "Text geschrieben", "Handy kann ihn lesen", true, S_MAIN);
  else if (r == -1) showMsg("FALSCHER TYP", "Nur NTAG/Ultralight", typeName(dstType), false, S_TEXT_WAIT);
  else if (r == -2) showMsg("ZU LANG", "Text passt nicht", "auf diesen Tag", false, S_TEXT_EDIT);
  else              showMsg("FEHLER", "Schreiben fehlgeschl.", "Tag gesperrt?", false, S_TEXT_WAIT);
}

const char* MANUAL_TYPE_ITEMS[] = {"MIFARE (4 Byte UID)", "NTAG/UL (7 Byte UID)", "Zurueck"};

void scrManualType(BtnEv b) {
  moveCursor(3);
  if (dirty) {
    header("ID MANUELL EINGEBEN");
    tft.setTextColor(C_GREY); tft.setTextSize(1);
    tft.setCursor(8, 22); tft.print("Kartentyp waehlen:");
    drawMenu(MANUAL_TYPE_ITEMS, 3, 40, 3);
    footer("Lang druecken = zurueck");
    dirty = false;
  }
  if (b == B_LONG) { go(S_MAIN); return; }
  if (b != B_CLICK) return;
  if (cursor == 2) { go(S_MAIN); return; }
  manualType   = (cursor == 0) ? T_CLASSIC : T_UL;
  manualUidLen = (cursor == 0) ? 4 : 7;
  textBuf[0] = 0; hexIdx = 0;
  go(S_MANUAL_EDIT);
}

void scrManualEdit(BtnEv b) {
  int maxlen = manualUidLen * 2;   // Hex-Zeichen
  int d = encDelta();
  if (d) { hexIdx = (hexIdx + d) % (NHEX + 2); if (hexIdx < 0) hexIdx += NHEX + 2; dirty = true; }
  if (dirty) {
    header("UID EINGEBEN");
    tft.drawRect(4, 22, 152, 26, C_GREY);
    tft.setTextColor(ST77XX_YELLOW); tft.setTextSize(1);
    int len = strlen(textBuf);
    tft.setCursor(8, 26); tft.print(len ? textBuf : "-");
    tft.setTextColor(C_GREY); tft.setCursor(8, 37);
    tft.printf("%d/%d Hex (%d Byte)", len, maxlen, manualUidLen);

    for (int o = -3; o <= 3; o++) {
      int i = ((hexIdx + o) % (NHEX + 2) + NHEX + 2) % (NHEX + 2);
      int x = 80 + o * 20 - (o == 0 ? 9 : 3);
      tft.setTextSize(o == 0 ? 3 : 1);
      tft.setTextColor(o == 0 ? ST77XX_YELLOW : C_GREY);
      tft.setCursor(o == 0 && i >= NHEX ? 56 : x, o == 0 ? 60 : 68);
      if (i == HIDX_DEL)     tft.print(o == 0 ? "DEL" : "<");
      else if (i == HIDX_OK) tft.print(o == 0 ? "OK" : "#");
      else { char c = HEXSET[i]; tft.print(c); }
    }
    tft.setTextSize(1);
    footer("Klick=Zeichen  Lang=Abbruch");
    dirty = false;
  }
  if (b == B_LONG) { go(S_MANUAL_TYPE); return; }
  if (b == B_CLICK) {
    int len = strlen(textBuf);
    if (hexIdx == HIDX_DEL) { if (len) textBuf[len - 1] = 0; }
    else if (hexIdx == HIDX_OK) {
      if (len != maxlen) {
        char l1[28]; snprintf(l1, sizeof(l1), "%d Hex-Zeichen noetig", maxlen);
        showMsg("UNGUELTIG", l1, "weiter eingeben", false, S_MANUAL_EDIT);
        return;
      }
      memset(&cur, 0, sizeof(cur));
      hexToBytes(textBuf, cur.uid, 7);
      cur.uidLen = manualUidLen;
      cur.type   = manualType;
      cur.sak    = (manualType == T_CLASSIC) ? 0x08 : 0x00;
      cur.len    = 0;
      cur.okMask = 0;
      ledOk();
      go(S_READ_RESULT);
      return;
    }
    else if (len < maxlen) { textBuf[len] = HEXSET[hexIdx]; textBuf[len + 1] = 0; }
    dirty = true;
  }
}

void scrMsg(BtnEv b) {
  if (dirty) {
    header(msgTitle, msgOk ? C_OK : C_ERR);
    tft.setTextColor(C_TEXT); tft.setTextSize(1);
    tft.setCursor(8, 44); tft.print(msgLine1);
    tft.setCursor(8, 58); tft.print(msgLine2);
    footer("Klick = weiter");
    dirty = false;
  }
  if (b != B_NONE) { ledIdle(); go(msgNext); }
}

void scrInfo(BtnEv b) {
  if (dirty) {
    header("INFO");
    tft.setTextColor(C_TEXT); tft.setTextSize(1);
    tft.setCursor(8, 26);
    if (nfcOk) tft.printf("PN532 FW %d.%d", (int)((nfcVer >> 16) & 0xFF), (int)((nfcVer >> 8) & 0xFF));
    else       tft.print("PN532: nicht gefunden");
    tft.setCursor(8, 40); tft.printf("Gespeichert: %d/%d", countSlots(), MAX_SLOTS);
    tft.setCursor(8, 54); tft.printf("Flash frei: %u KB", (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024));
    tft.setTextColor(C_TEXT);
    tft.setCursor(8, 80); tft.print("HSLU IIP");
    footer("Klick = zurueck");
    dirty = false;
  }
  if (b != B_NONE) go(S_MAIN);
}

void setup() {
  Serial.begin(115200); delay(200);
  Serial.println(F("\n=== NFC Reader v2 startet ==="));

  pixel.begin(); pixel.setBrightness(60); setLed(0, 0, 20);

  pinMode(ENC_A, INPUT_PULLUP); pinMode(ENC_B, INPUT_PULLUP); pinMode(ENC_SW, INPUT_PULLUP);
  encState = (digitalRead(ENC_A) << 1) | digitalRead(ENC_B);
  delay(5);
  btnIdle = digitalRead(ENC_SW);
  Serial.printf("Encoder: A=%d B=%d SW=%d (Ruhe sollte 1 sein bei SW)\n", digitalRead(ENC_A), digitalRead(ENC_B), digitalRead(ENC_SW));
  attachInterrupt(digitalPinToInterrupt(ENC_A), encISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_B), encISR, CHANGE);

  if (!LittleFS.begin(true)) Serial.println(F("FEHLER: LittleFS"));
  else { scanSlots(); Serial.printf("LittleFS ok, %d Karten gespeichert\n", countSlots()); }

  Serial2.begin(115200, SERIAL_8N1, NFC_RX, NFC_TX);
  pn532hsu.wakeup();
  for (int t = 0; t < 3 && !nfcVer; t++) { nfcVer = nfc.getFirmwareVersion(); if (!nfcVer) delay(120); }
  if (nfcVer) {
    nfcOk = true;
    Serial.printf("PN532 FW %d.%d\n", (int)((nfcVer >> 16) & 0xFF), (int)((nfcVer >> 8) & 0xFF));
    nfc.SAMConfig();
  } else {
    Serial.println(F("FEHLER: PN532 nicht gefunden."));
  }

  gpio_reset_pin((gpio_num_t)TFT_DC);
  gpio_reset_pin((gpio_num_t)TFT_RST);
  pinMode(TFT_BLK, OUTPUT); digitalWrite(TFT_BLK, HIGH);
  SPI.begin(TFT_SCLK, TFT_MISO, TFT_MOSI, TFT_CS);
  tft.initR(TFT_INIT);
  tft.setRotation(TFT_ROTATION);
  C_HEAD = tft.color565(0, 70, 140);
  C_SEL  = tft.color565(0, 200, 220);
  C_GREY = tft.color565(120, 120, 120);
  C_OK   = tft.color565(0, 140, 0);
  C_ERR  = tft.color565(170, 0, 0);

  ledIdle();
  go(S_MAIN);
}

void loop() {
  BtnEv b = pollButton();
  if (b != B_NONE) Serial.printf("Taste: %s\n", b == B_CLICK ? "Klick" : "Lang");
  switch (scr) {
    case S_MAIN:        scrMain(b); break;
    case S_READ_WAIT:   scrReadWait(b); break;
    case S_READ_RESULT: scrReadResult(b); break;
    case S_LIST:        scrList(b); break;
    case S_CARD:        scrCard(b); break;
    case S_DUMP:        scrDump(b); break;
    case S_WRITE_WAIT:  scrWriteWait(b); break;
    case S_DEL_CONFIRM: scrDelConfirm(b); break;
    case S_TEXT_EDIT:   scrTextEdit(b); break;
    case S_TEXT_WAIT:   scrTextWait(b); break;
    case S_MANUAL_TYPE: scrManualType(b); break;
    case S_MANUAL_EDIT: scrManualEdit(b); break;
    case S_MSG:         scrMsg(b); break;
    case S_INFO:        scrInfo(b); break;
  }
  delay(2);
}
