#!/usr/bin/env python3
"""
IIP – RFID/NFC-Projekt (HSLU)
Geraet:   RFID-Reader (Proxmark3-Menue)
Hardware: Raspberry Pi 4B, Proxmark3 Easy, ST7735S, Drehencoder, WS2812
Version:  4.0 · 11/2026
Doku:     rfid-reader-pi/README.md (Verkabelung, Installation)
Edukativ und defensiv – nur eigene Karten verwenden.
"""

import json
import os
import queue
import re
import subprocess
import threading
import time

from luma.core.interface.serial import spi
from luma.core.render import canvas
from luma.lcd.device import st7735

from gpiozero import Button, RotaryEncoder

D_WIDTH, D_HEIGHT = 160, 128
D_H_OFFSET, D_V_OFFSET = 0, 0
D_ROTATE = 2          # 180 Grad gedreht (0 = normal)
D_BGR = False

TFT_DC  = 24
TFT_RST = 25
TFT_BLK = 18

LED_PIN   = 12
LED_COUNT = 1

ENC_A  = 17
ENC_B  = 27
ENC_SW = 22
LONG_PRESS = 0.7

PM3_CMD = ["pm3", "-c"]
PM3_TIMEOUT = 60

CARDS_FILE = os.path.expanduser("~/pm3_cards.json")

TITLE_MAIN = "RFID READER"

C_BG   = (0, 0, 0)
C_TEXT = (255, 255, 255)
C_HEAD = (0, 70, 140)
C_SEL  = (0, 200, 220)
C_GREY = (120, 120, 120)
C_OK   = (0, 140, 0)
C_ERR  = (170, 0, 0)
C_UID  = (255, 255, 0)
C_SELT = (0, 0, 0)

LED_IDLE = (0, 0, 255)
LED_WAIT = (255, 140, 0)
LED_OK   = (0, 255, 0)
LED_ERR  = (255, 0, 0)
LED_BRIGHT = 0.3

GLCD = bytes.fromhex(
    "00000000003e5b4f5b3e3e6b4f6b3e1c3e7c3e1c183c7e3c181c577d571c1c5e7f5e1c00183c1800"
    "ffe7c3e7ff0018241800ffe7dbe7ff30483a060e2629792926407f050507407f05253f5a3ce73c5a"
    "7f3e1c1c08081c1c3e7f14227f22145f5f005f5f06097f017f006689956a606060606094a2ffa294"
    "08047e040810207e201008082a1c08081c2a08081e101010100c1e0c1e0c30383e3830060e3e0e06"
    "000000000000005f00000007000700147f147f14242a7f2a12231308646236495620500008070300"
    "001c2241000041221c002a1c7f1c2a08083e08080080703000080808080800006060002010080402"
    "3e5149453e00427f400072494949462141494d331814127f1027454545393c4a4949314121110907"
    "3649494936464949291e000014000000403400000008142241141414141400412214080201590906"
    "3e415d594e7c1211127c7f494949363e414141227f4141413e7f494949417f090909013e41415173"
    "7f0808087f00417f41002040413f017f081422417f404040407f021c027f7f0408107f3e4141413e"
    "7f090909063e4151215e7f09192946264949493203017f01033f4040403f1f2040201f3f4038403f"
    "631408146303047804036159494d43007f4141410204081020004141417f04020102044040404040"
    "000307080020545478407f284444383844444428384444287f385454541800087e090218a4a49c78"
    "7f0804047800447d40002040403d007f1028440000417f40007c047804787c080404783844444438"
    "fc1824241818242418fc7c08040408485454542404043f44243c4040207c1c2040201c3c4030403c"
    "44281028444c9090907c4464544c4400083641000000770000004136080002010204023c2623263c"
    "1ea1a161123a4040207a385454555921555579412254547842215554784020545579400c1e527212"
    "3955555559395454545939555454580000457c410002457d420001457c407d1211127df0282528f0"
    "7c545545002054547c547c0a097f4932494949323a4444443a324a4848303a4141217a3a42402078"
    "009da0a07d3d4242423d3d4040403d3c24ff2424487e4943662b2ffc2f2bff0929f620c0887e0903"
    "20545479410000447d413048484a32384040227a007a0a0a727d0d19317d2629292f282629292926"
    "30484d4020380808080808080808382f10c8acba2f102834fa00007b000008142a142222142a1408"
    "5500550055aa55aa55aaff55ff55ff000000ff00101010ff00141414ff001010ff00ff1010f010f0"
    "141414fc001414f700ff0000ff00ff1414f404fc141417101f10101f101f1414141f00101010f000"
    "0000001f101010101f10101010f010000000ff101010101010101010ff10000000ff140000ff00ff"
    "00001f10170000fc04f414141710171414f404f40000ff00f714141414141414f700f71414141714"
    "10101f101f141414f4141010f010f000001f101f0000001f14000000fc140000f010f01010ff10ff"
    "141414ff141010101f00000000f010fffffffffff0f0f0f0f0ffffff0000000000ffff0f0f0f0f0f"
    "3844443844fc4a4a4a347e02020606027e027e0263554941633844443c04407e201e2006027e0202"
    "99a5e7a5991c2a492a1c4c7201724c304a4d4d303048784830bc625a463d3e494949007e0101017e"
    "2a2a2a2a2a44445f444440514a444040444a51400000ff0103e080ff000008086b6b083612362436"
    "060f090f06000018180000001010003040ff0101001f01011e00191d1712003c3c3c3c0000000000"
)


def gfx_text(draw, x, y, text, color, size=1):
    for ch in str(text):
        c = ord(ch)
        if c > 255:
            c = ord("?")
        base = c * 5
        for i in range(5):
            col = GLCD[base + i]
            for j in range(8):
                if col & (1 << j):
                    px, py = x + i * size, y + j * size
                    if size == 1:
                        draw.point((px, py), fill=color)
                    else:
                        draw.rectangle((px, py, px + size - 1, py + size - 1), fill=color)
        x += 6 * size


def fit(text, x=0, size=1):
    return str(text)[: max(0, (D_WIDTH - x) // (6 * size))]


def make_display():
    serial = spi(port=0, device=0, gpio_DC=TFT_DC, gpio_RST=TFT_RST, bus_speed_hz=16_000_000)
    return st7735(serial, width=D_WIDTH, height=D_HEIGHT, rotate=D_ROTATE,
                  h_offset=D_H_OFFSET, v_offset=D_V_OFFSET, bgr=D_BGR,
                  gpio_LIGHT=TFT_BLK, active_low=False)

device = make_display()

events = queue.Queue()

encoder = RotaryEncoder(ENC_A, ENC_B, max_steps=0)


def _make_button():
    from gpiozero import DigitalInputDevice
    probe = DigitalInputDevice(ENC_SW, pull_up=True)
    time.sleep(0.05)
    low_at_rest = sum(probe.value for _ in range(20)) > 10
    probe.close()
    if low_at_rest:
        print("Taster: Ruhepegel LOW -> active-high", flush=True)
        return Button(ENC_SW, pull_up=None, active_state=True,
                      bounce_time=0.05, hold_time=LONG_PRESS)
    print("Taster: Ruhepegel HIGH -> active-low", flush=True)
    return Button(ENC_SW, pull_up=True, bounce_time=0.05, hold_time=LONG_PRESS)

button = _make_button()
encoder.when_rotated_clockwise = lambda: events.put("cw")
encoder.when_rotated_counter_clockwise = lambda: events.put("ccw")

CLICK_MIN = 0.03
CLICK_GAP = 0.35
_btn = {"t_press": 0.0, "t_click": 0.0, "long": False}


def _on_press():
    _btn["t_press"] = time.monotonic()
    _btn["long"] = False


def _on_held():
    _btn["long"] = True
    _btn["t_click"] = time.monotonic()
    events.put("long")


def _on_release():
    now = time.monotonic()
    if _btn["long"]:
        return
    dur = now - _btn["t_press"]
    if dur < CLICK_MIN or now - _btn["t_click"] < CLICK_GAP:
        print(f"Taste: Prellen ignoriert ({dur * 1000:.0f} ms)", flush=True)
        return
    _btn["t_click"] = now
    events.put("press")
button.when_pressed = _on_press
button.when_held = _on_held
button.when_released = _on_release

_pixels = None
_led_tries = 0


def _led_init():
    global _pixels, _led_tries
    _led_tries += 1
    try:
        import board
        import neopixel
        _pixels = neopixel.NeoPixel(getattr(board, f"D{LED_PIN}"), LED_COUNT, brightness=LED_BRIGHT, auto_write=True)
        print("WS2812 aktiv", flush=True)
    except Exception as e:
        print(f"WS2812 nicht aktiv: {e}", flush=True)
        _pixels = None
    if os.path.isdir("/sys/module/snd_bcm2835"):
        print("WARNUNG: Audio-Treiber snd_bcm2835 geladen -> stoert die WS2812-LED. "
              "dtparam=audio=off setzen!", flush=True)


def set_led(color):
    global _pixels
    if _pixels is None and _led_tries < 5:
        _led_init()
    if _pixels is not None:
        try:
            _pixels.fill(color)
        except Exception as e:
            print(f"WS2812 Fehler: {e}", flush=True)
            _pixels = None

_led_init()
set_led(LED_IDLE)


def drain_events():
    try:
        while True:
            events.get_nowait()
    except queue.Empty:
        pass


def _clear(draw):
    draw.rectangle((0, 0, D_WIDTH - 1, D_HEIGHT - 1), fill=C_BG)


def _header(draw, title, color=C_HEAD):
    draw.rectangle((0, 0, D_WIDTH - 1, 15), fill=color)
    gfx_text(draw, 4, 4, fit(title, 4), C_TEXT)


def _footer(draw, text):
    gfx_text(draw, 4, 118, fit(text, 4), C_GREY)


def _info(draw, info_lines, y=22):
    if not info_lines:
        return
    lw = max(len(l) for l, _, _ in info_lines)
    vx = 4 + 6 * (lw + 1) if lw else 8
    for k, (label, value, color) in enumerate(info_lines):
        yy = y + k * 12
        if label:
            gfx_text(draw, 4, yy, label, C_GREY)
            gfx_text(draw, vx, yy, fit(value, vx), color)
        else:
            gfx_text(draw, 8, yy, fit(value, 8), color)


def _menu_rows(draw, items, cursor, scroll, y0, vis):
    for i in range(vis):
        idx = scroll + i
        if idx >= len(items):
            break
        y = y0 + i * 14
        sel = idx == cursor
        if sel:
            draw.rectangle((0, y - 2, D_WIDTH - 1, y + 10), fill=C_SEL)
        gfx_text(draw, 8, y, fit(("> " if sel else "  ") + str(items[idx]), 8),
                 C_SELT if sel else C_TEXT)
    if scroll > 0:
        gfx_text(draw, 152, y0, "^", C_GREY)
    if scroll + vis < len(items):
        gfx_text(draw, 152, y0 + (vis - 1) * 14, "v", C_GREY)


def menu(title, items, title_color=C_HEAD, footer="Lang druecken = zurueck",
         allow_back=True, info_lines=None):
    if info_lines:
        y0 = 22 + 12 * len(info_lines) + 8
        footer_used = None
    else:
        y0 = 24
        footer_used = footer
    vis = max(1, min(6, (116 - y0) // 14))
    cursor, scroll = 0, 0
    drain_events()
    while True:
        if cursor < scroll:
            scroll = cursor
        if cursor >= scroll + vis:
            scroll = cursor - vis + 1
        with canvas(device) as draw:
            _clear(draw)
            _header(draw, title, title_color)
            _info(draw, info_lines)
            _menu_rows(draw, items, cursor, scroll, y0, vis)
            if footer_used:
                _footer(draw, footer_used)
        steps, btn = next_input()
        cursor = max(0, min(cursor + steps, len(items) - 1))
        if btn == "press":
            return cursor
        if btn == "long" and allow_back:
            return None


def next_input():
    ev = events.get()
    steps = 0
    while True:
        if ev == "cw":
            steps += 1
        elif ev == "ccw":
            steps -= 1
        else:
            return steps, ev
        try:
            ev = events.get_nowait()
        except queue.Empty:
            return steps, None


def show_wait(title, line1, line2=""):
    set_led(LED_WAIT)
    with canvas(device) as draw:
        _clear(draw)
        _header(draw, title)
        gfx_text(draw, 8, 44, fit(line1, 8), C_TEXT)
        gfx_text(draw, 8, 60, fit(line2, 8), C_GREY)
        _footer(draw, "Bitte warten...")


def show_message(title, lines, ok=None):
    color = C_OK if ok else C_ERR if ok is False else C_HEAD
    if ok is True:
        set_led(LED_OK)
    elif ok is False:
        set_led(LED_ERR)
    y = 44 if len(lines) <= 2 else max(22, 44 - (len(lines) - 2) * 14)
    with canvas(device) as draw:
        _clear(draw)
        _header(draw, title, color)
        for ln in lines:
            gfx_text(draw, 8, y, fit(ln, 8), C_TEXT)
            y += 14
        _footer(draw, "Klick = weiter")
    drain_events()
    while events.get() not in ("press", "long"):
        pass
    set_led(LED_IDLE)

_pm3_lock = threading.Lock()


def pm3(command):
    with _pm3_lock:
        try:
            res = subprocess.run(PM3_CMD + [command],
                                 capture_output=True, text=True, timeout=PM3_TIMEOUT)
            return res.stdout + res.stderr
        except FileNotFoundError:
            return "__NO_CLIENT__"
        except subprocess.TimeoutExpired:
            return "__TIMEOUT__"

_pm3_info = {"text": "wird geprueft..."}


def _pm3_info_refresh():
    out = pm3("hw version")
    if out in ("__NO_CLIENT__", "__TIMEOUT__") or "Proxmark" not in out:
        _pm3_info["text"] = "nicht gefunden"
    else:
        m = re.search(r"(Iceman\S*|RRG\S*)", out)
        _pm3_info["text"] = m.group(1)[:14] if m else "verbunden"


def pm3_info_async():
    threading.Thread(target=_pm3_info_refresh, daemon=True).start()


def _find(pattern, text):
    m = re.search(pattern, text)
    return m.group(1).strip() if m else None


def read_card():
    show_wait("KARTE LESEN", "Karte dranhalten...", "HF wird gelesen")
    out = pm3("hf 14a reader")

    if out == "__NO_CLIENT__":
        show_message("FEHLER", ["pm3 nicht gefunden", "Client installiert?"], ok=False)
        return None
    if out == "__TIMEOUT__":
        show_message("FEHLER", ["Zeitueberschreitung", "Proxmark verbunden?"], ok=False)
        return None

    uid = _find(r"UID:\s*([0-9A-Fa-f ]+)", out)
    if uid:
        sak = _find(r"SAK:\s*([0-9A-Fa-f]+)", out)
        atqa = _find(r"ATQA:\s*([0-9A-Fa-f ]+)", out)
        set_led(LED_OK)
        return {"freq": "HF", "type": "ISO14443A", "uid": uid.replace(" ", "").upper(),
                "sak": sak or "", "atqa": (atqa or "").replace(" ", "")}

    show_wait("KARTE LESEN", "Karte dranhalten...", "LF (125 kHz) wird gelesen")
    out = pm3("lf search")
    em = _find(r"EM 410x ID\s*([0-9A-Fa-f]+)", out)
    if em:
        set_led(LED_OK)
        return {"freq": "LF", "type": "EM410x", "uid": em.upper()}

    hid = _find(r"HID.*?FC:\s*\d+.*?Card:\s*\d+", out)
    if hid or "HID Prox" in out:
        set_led(LED_OK)
        return {"freq": "LF", "type": "HID", "uid": "-",
                "raw": out.strip().splitlines()[-1][:40]}

    show_message("NICHTS GEFUNDEN", ["Keine Karte erkannt", "Richtig aufgelegt?"], ok=False)
    return None


def clone_card(card):
    t = card.get("type")
    if t == "EM410x":
        show_wait("AUF KARTE SCHREIBEN", "T5577 dranhalten...", "Typ: EM410x")
        out = pm3(f"lf em 410x clone --id {card['uid']}")
        ok = "Done" in out or "written" in out.lower() or "Success" in out
    elif t == "ISO14443A":
        show_wait("AUF KARTE SCHREIBEN", "Magic Card dranhalten", "Typ: Gen1a (nur UID)")
        out = pm3(f"hf mf csetuid --uid {card['uid']}")
        ok = "Old UID" in out or "New UID" in out or "success" in out.lower()
    else:
        show_message("NICHT MOEGLICH", [f"Typ {t} kann nicht", "kopiert werden"], ok=False)
        return
    if ok:
        show_message("FERTIG", ["Karte geschrieben", "Karte entfernen"], ok=True)
    else:
        show_message("FEHLER", ["Nichts geschrieben", "Kartentyp passend?"], ok=False)


def load_cards():
    if os.path.exists(CARDS_FILE):
        try:
            with open(CARDS_FILE, "r") as f:
                return json.load(f)
        except (json.JSONDecodeError, OSError):
            return []
    return []


def save_cards(cards):
    with open(CARDS_FILE, "w") as f:
        json.dump(cards, f, indent=2)


def _freq_text(card):
    return "125 kHz" if card.get("freq") == "LF" else "13,56 MHz"


def _card_info(card):
    return [("UID", card.get("uid", "-"), C_UID),
            ("Typ", f"{card.get('type', '-')} {_freq_text(card)}", C_TEXT),
            ("", card.get("time", ""), C_GREY)]


def action_read():
    card = read_card()
    if not card:
        return
    info = [("UID", card.get("uid", "-"), C_UID),
            ("Typ", card.get("type", "-"), C_TEXT),
            ("", _freq_text(card), C_GREY)]
    choice = menu("KARTE GELESEN", ["Speichern", "Zurueck"], title_color=C_OK,
                  info_lines=info)
    if choice == 0:
        cards = load_cards()
        card["name"] = f"Karte {len(cards) + 1:02d}"
        card["time"] = time.strftime("%d.%m %H:%M")
        cards.append(card)
        save_cards(cards)
        show_message("GESPEICHERT", ["Karte gespeichert", f'als "{card["name"]}"'], ok=True)
    set_led(LED_IDLE)


def action_saved():
    while True:
        cards = load_cards()
        if not cards:
            show_message("GESPEICHERTE KARTEN", ["Noch keine Karten."])
            return
        items = ["< Zurueck"] + [f"{c.get('name', '?')} {c.get('uid', '')[:8]}" for c in cards]
        idx = menu("GESPEICHERTE KARTEN", items)
        if idx is None or idx == 0:
            return
        card_detail(cards[idx - 1], idx - 1)


def card_detail(card, idx):
    while True:
        choice = menu(card.get("name", "KARTE"),
                      ["Auf Karte schreiben", "Loeschen", "Zurueck"],
                      info_lines=_card_info(card))
        if choice is None or choice == 2:
            return
        if choice == 0:
            clone_card(card)
        elif choice == 1:
            conf = menu("LOESCHEN?", ["Nein", "Ja, loeschen"], title_color=C_ERR,
                        info_lines=[("", f"{card.get('name', 'Karte')} wirklich", C_TEXT),
                                    ("", "loeschen?", C_TEXT)])
            if conf == 1:
                cards = load_cards()
                if idx < len(cards):
                    cards.pop(idx)
                    save_cards(cards)
                show_message("GELOESCHT", [card.get("name", "Karte"), "wurde geloescht"], ok=True)
                return


def action_info():
    ips = get_ips()
    lines = ["Proxmark3: " + _pm3_info["text"]]
    pm3_info_async()
    lines.append(f"Gespeichert: {len(load_cards())} Karten")
    lines.append("IP: " + (ips[0] if ips else "-"))
    lines.append("")
    lines.append("Nur eigene Karten!")
    show_message("INFO", lines)

CHARSET = (" ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
           "0123456789.,-_!?:/@#$%&*+=")


def text_input(title, maxlen=63):
    buf = []
    entries = list(CHARSET) + ["DEL", "OK"]
    n = len(entries)
    idx = 1
    drain_events()
    while True:
        cur = "".join(buf)
        with canvas(device) as draw:
            _clear(draw)
            _header(draw, title)
            draw.rectangle((4, 22, 155, 47), outline=C_GREY)
            gfx_text(draw, 8, 26, cur[-24:], C_TEXT)
            gfx_text(draw, 8, 37, f"{len(cur)}/{maxlen} Zeichen", C_GREY)
            for o in range(-3, 4):
                i = (idx + o) % n
                e = entries[i]
                special = e in ("DEL", "OK")
                if o == 0:
                    x = 56 if special else 80 - 9
                    gfx_text(draw, x, 60, "_" if e == " " else e, C_UID, size=3)
                else:
                    x = 80 + o * 20 - 3
                    s = "<" if e == "DEL" else "#" if e == "OK" else "_" if e == " " else e
                    gfx_text(draw, x, 68, s, C_GREY)
            _footer(draw, "Klick=Zeichen Lang=Abbruch")
        steps, btn = next_input()
        idx = (idx + steps) % n
        if btn == "long":
            return None
        if btn == "press":
            e = entries[idx]
            if e == "DEL":
                if buf:
                    buf.pop()
            elif e == "OK":
                return "".join(buf)
            elif len(buf) < maxlen:
                buf.append(e)

HEXSET = "0123456789ABCDEF"


def hex_input(title, maxlen, hint=""):
    """Hex-Eingabe per Encoder (0-9, A-F). Gibt Grossbuchstaben-Hex zurueck."""
    buf = []
    entries = list(HEXSET) + ["DEL", "OK"]
    n = len(entries)
    idx = 0
    drain_events()
    while True:
        cur = "".join(buf)
        with canvas(device) as draw:
            _clear(draw)
            _header(draw, title)
            draw.rectangle((4, 22, 155, 47), outline=C_GREY)
            gfx_text(draw, 8, 26, cur[-24:] or "-", C_UID)
            lbl = f"{len(cur)}/{maxlen} Hex" + (f"  {hint}" if hint else "")
            gfx_text(draw, 8, 37, fit(lbl, 8), C_GREY)
            for o in range(-3, 4):
                i = (idx + o) % n
                e = entries[i]
                special = e in ("DEL", "OK")
                if o == 0:
                    x = 56 if special else 80 - 9
                    gfx_text(draw, x, 60, e, C_UID, size=3)
                else:
                    x = 80 + o * 20 - 3
                    s = "<" if e == "DEL" else "#" if e == "OK" else e
                    gfx_text(draw, x, 68, s, C_GREY)
            _footer(draw, "Klick=Zeichen Lang=Abbruch")
        steps, btn = next_input()
        idx = (idx + steps) % n
        if btn == "long":
            return None
        if btn == "press":
            e = entries[idx]
            if e == "DEL":
                if buf:
                    buf.pop()
            elif e == "OK":
                return "".join(buf)
            elif len(buf) < maxlen:
                buf.append(e)


# Manuell eingebbare Kartentypen: (Menuename, type, freq, Hex-Laenge, Hinweis)
MANUAL_TYPES = [
    ("EM410x (125 kHz)",   "EM410x",     "LF", 10, "5 Byte"),
    ("MIFARE UID (13,56)", "ISO14443A",  "HF",  8, "4 Byte"),
]


def action_manual():
    labels = [t[0] for t in MANUAL_TYPES] + ["Zurueck"]
    sel = menu("ID EINGEBEN", labels, info_lines=[("", "Kartentyp waehlen", C_TEXT)])
    if sel is None or sel == len(MANUAL_TYPES):
        return
    name, ctype, freq, hexlen, hint = MANUAL_TYPES[sel]
    uid = hex_input(fit(name.split(" ")[0] + " ID", 4), hexlen, hint)
    if uid is None:
        return
    if len(uid) != hexlen:
        show_message("UNGUELTIG", [f"{hexlen} Hex-Zeichen noetig", f"({len(uid)} eingegeben)"],
                     ok=False)
        return
    card = {"freq": freq, "type": ctype, "uid": uid, "manual": True}
    while True:
        info = [("UID", uid, C_UID),
                ("Typ", ctype, C_TEXT),
                ("", _freq_text(card) + " (manuell)", C_GREY)]
        choice = menu("ID EINGEGEBEN", ["Speichern", "Auf Karte schreiben", "Zurueck"],
                      title_color=C_OK, info_lines=info)
        if choice is None or choice == 2:
            set_led(LED_IDLE)
            return
        if choice == 0:
            cards = load_cards()
            card["name"] = f"Karte {len(cards) + 1:02d}"
            card["time"] = time.strftime("%d.%m %H:%M")
            cards.append(card)
            save_cards(cards)
            show_message("GESPEICHERT", ["Karte gespeichert", f'als "{card["name"]}"'], ok=True)
        elif choice == 1:
            clone_card(card)

_ENV_C = dict(os.environ, LC_ALL="C", LANG="C")


def _run(cmd, timeout=30):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, env=_ENV_C)
        return r.returncode, (r.stdout + r.stderr)
    except FileNotFoundError:
        return 127, "__NO_CMD__"
    except subprocess.TimeoutExpired:
        return 124, "__TIMEOUT__"


def _iface_ip(iface):
    rc, out = _run(["ip", "-4", "-o", "addr", "show", iface], timeout=5)
    m = re.search(r"inet (\d+\.\d+\.\d+\.\d+)", out) if rc == 0 else None
    return m.group(1) if m else None


def get_ips():
    ips = []
    wlan = _iface_ip("wlan0")
    if wlan:
        ips.append(wlan)
    rc, out = _run(["hostname", "-I"], timeout=5)
    if rc == 0:
        ips += [ip for ip in out.split() if ip.count(".") == 3 and ip not in ips]
    return ips


def current_ssid():
    rc, out = _run(["nmcli", "-t", "-f", "DEVICE,TYPE,CONNECTION", "dev"], timeout=8)
    for line in out.splitlines():
        parts = line.split(":", 2)
        if len(parts) == 3 and parts[1] == "wifi" and parts[2] and parts[2] != "--":
            return parts[2]
    return None


def scan_wifi():
    _run(["nmcli", "dev", "wifi", "rescan"], timeout=15)
    rc, out = _run(["nmcli", "-t", "-f", "SIGNAL,SSID", "dev", "wifi", "list"], timeout=20)
    if out == "__NO_CMD__":
        return None
    seen, nets = set(), []
    for line in out.splitlines():
        if ":" not in line:
            continue
        sig, ssid = line.split(":", 1)
        ssid = ssid.strip()
        if not ssid or ssid in seen:
            continue
        seen.add(ssid)
        try:
            nets.append((int(sig), ssid))
        except ValueError:
            nets.append((0, ssid))
    nets.sort(reverse=True)
    return [ssid for _, ssid in nets]


def connect_wifi(ssid, password):
    cmd = ["nmcli", "dev", "wifi", "connect", ssid]
    if password:
        cmd += ["password", password]
    rc, out = _run(cmd, timeout=45)
    return rc == 0 and "successfully" in out.lower(), out


def action_wifi_connect():
    show_wait("WLAN VERBINDEN", "Suche WLANs...")
    nets = scan_wifi()
    if nets is None:
        show_message("FEHLER", ["nmcli nicht gefunden", "NetworkManager aktiv?"], ok=False)
        return
    if not nets:
        show_message("WLAN", ["Keine Netze gefunden"], ok=False)
        return
    set_led(LED_IDLE)
    idx = menu("WLAN WAEHLEN", ["< Zurueck"] + nets)
    if idx is None or idx == 0:
        return
    ssid = nets[idx - 1]
    pw = text_input("PASSWORT")
    if pw is None:
        return
    show_wait("WLAN VERBINDEN", "Verbinde mit:", ssid)
    ok, out = connect_wifi(ssid, pw)
    if ok:
        ips = get_ips()
        ip = ips[0] if ips else "-"
        show_message("VERBUNDEN", [ssid, "IP: " + ip, "SSH:", "ssh iip@" + ip], ok=True)
    else:
        low = out.lower()
        reason = "Passwort falsch?" if ("secrets" in low or "password" in low) else "Nicht verbunden"
        show_message("FEHLGESCHLAGEN", [ssid, reason], ok=False)


def action_network():
    while True:
        ips = get_ips()
        ssid = current_ssid()
        info = [("WLAN", ssid or "nicht verbunden", C_TEXT if ssid else C_GREY),
                ("IP", ips[0] if ips else "-", C_UID if ips else C_GREY)]
        choice = menu("NETZWERK", ["WLAN verbinden", "Aktualisieren", "Zurueck"],
                      info_lines=info)
        if choice is None or choice == 2:
            return
        if choice == 0:
            action_wifi_connect()

MAIN_ITEMS = ["Karte lesen", "ID manuell eingeben", "Gespeicherte Karten",
              "Netzwerk / IP", "Info"]


def _watch_for_update():
    path = os.path.abspath(__file__)
    try:
        start = os.path.getmtime(path)
    except OSError:
        return
    while True:
        time.sleep(3)
        try:
            changed = os.path.getmtime(path) != start
        except OSError:
            continue
        if changed and _pm3_lock.acquire(blocking=False):
            print("Neue Version erkannt -> Neustart", flush=True)
            os._exit(0)


def main():
    threading.Thread(target=_watch_for_update, daemon=True).start()
    pm3_info_async()
    while True:
        set_led(LED_IDLE)
        choice = menu(TITLE_MAIN, MAIN_ITEMS, footer="Drehen + Klicken", allow_back=False)
        if choice == 0:
            action_read()
        elif choice == 1:
            action_manual()
        elif choice == 2:
            action_saved()
        elif choice == 3:
            action_network()
        elif choice == 4:
            action_info()

if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        with canvas(device) as draw:
            _clear(draw)
            gfx_text(draw, 8, 60, "Beendet.", C_TEXT)
        print("\nBeendet.")
