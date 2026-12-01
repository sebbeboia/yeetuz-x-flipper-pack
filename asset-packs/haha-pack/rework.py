#!/usr/bin/env python3
"""Bygger HA-HA-splitten på nytt: '$' -> 9mm patron, og 'HA HA HA'-teksten får glitch/skurr.
Skriver: preview/ha_ha_v2.png, asset_packs/HAHA/Anims/ha_ha/frame_0.bm og bad_bt_splash.h
"""
import os, random
from PIL import Image

W, H = 128, 64
SRC = os.path.expanduser("~/Nedlastinger/Paint_2026-11-01T12_59_41.952Z.png")
random.seed(9)

im = Image.open(SRC).convert("L")
bw = im.point(lambda p: 0 if p < 128 else 255, "1")     # 1 = svart
px = bw.load()

def get(x, y):
    return px[x, y] == 0
def put(x, y, black=True):
    if 1 <= x <= W - 2 and 1 <= y <= H - 2:            # aldri utenfor rammen
        px[x, y] = 0 if black else 255
def hspan(y, x0, x1, black=True):
    for x in range(x0, x1 + 1):
        put(x, y, black)
def clear(x0, y0, x1, y1):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            put(x, y, False)

# ---------- 1) fjern '$' (x 9..32, y 2..62) ----------
clear(8, 1, 32, 62)

# ---------- 2) tegn 9mm-patron ----------
cx = 20
TOP, BOT = 3, 61
# prosjektil (ogive) y 3..22
for y in range(3, 23):
    t = (y - 3) / 19
    half = max(1, int(round(1 + 7 * (t ** 0.62))))
    hspan(y, cx - half, cx + half - 1)
# hylsekropp y 24..50 (munn-linje på y 23)
hspan(23, cx - 8, cx + 7)
for y in range(24, 51):
    hspan(y, cx - 8, cx + 7)
# utdragerspor y 51..53
for y in range(51, 54):
    hspan(y, cx - 6, cx + 5)
# rim y 54..56 (bredere)
for y in range(54, 57):
    hspan(y, cx - 9, cx + 8)
# bunn y 57..60
for y in range(57, 61):
    hspan(y, cx - 8, cx + 7)
# detaljer: munn-linje + én høydehighlight + tennhette
hspan(23, cx - 8, cx + 7, black=False)
for y in range(26, 49):
    put(16, y, black=False)
for x in range(cx - 4, cx + 3):
    put(x, 58, black=False)

# ---------- 3) glitch / skurr på teksten (x >= 33) ----------
X0, X1, Y0, Y1 = 33, 126, 2, 61

def snapshot(x0, x1, y0, y1):
    return {(x, y): get(x, y) for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)}

base = snapshot(X0, X1, Y0, Y1)

# 3a) tracking-feil: noen 1-2 px høye bånd forskyves sidelengs
for y0, height, dx in ((5, 1, 3), (9, 2, 2), (18, 1, -3), (26, 1, -2),
                        (30, 1, 2), (34, 2, 3), (43, 1, -2), (49, 1, 2),
                        (52, 2, -2), (56, 1, 3), (60, 1, 2)):
    for y in range(y0, y0 + height):
        row = [(x, base[(x, y)]) for x in range(X0, X1 + 1) if (x, y) in base]
        for x, _ in row:
            put(x, y, False)
        for x, v in row:
            if X0 <= x + dx <= X1:
                put(x + dx, y, v)

# 3c) tre små signaltap (korte hull, som borte bytes)
for y, x0, n in ((19, 97, 4), (44, 61, 3), (31, 112, 4)):
    for x in range(x0, x0 + n):
        put(x, y, False)

# ---------- 4) rammen tilbake ----------
hspan(0, 0, W - 1); hspan(H - 1, 0, W - 1)
for y in range(H):
    put(0, y); put(W - 1, y)

# ---------- 5) output ----------
OUT = os.path.expanduser("~/flipper-haha-pack")
os.makedirs(f"{OUT}/preview", exist_ok=True)
bw.convert("L").resize((W * 3, H * 3), Image.NEAREST).save(f"{OUT}/preview/ha_ha_v2.png")

data = bytearray([0x00])
for y in range(H):
    for bx in range(W // 8):
        b = 0
        for i in range(8):
            if get(bx * 8 + i, y): b |= (1 << i)
        data.append(b)
open(f"{OUT}/asset_packs/HAHA/Anims/ha_ha/frame_0.bm", "wb").write(bytes(data))

hdr = ["#pragma once",
       f"/* 128x64 1-bit splash, XBM (LSB-first), {len(data)} bytes.",
       " * Kilde: Paint 128x64, '$' erstattet av 9mm-patron, HA HA-tekst glitchet,",
       " * generert av ~/flipper-haha-pack/rework.py */",
       "#include <stdint.h>",
       "", "#define BAD_BT_SPLASH_W 128", "#define BAD_BT_SPLASH_H 64", "",
       f"static const uint8_t bad_bt_splash[{len(data)}] = {{"]
for i in range(0, len(data), 12):
    hdr.append("    " + " ".join(f"0x{b:02x}," for b in data[i:i + 12]))
hdr.append("};")
open(os.path.expanduser("~/flipper-bad-bluetooth/bad_bt_splash.h"), "w").write("\n".join(hdr) + "\n")

print("frame_0.bm:", len(data), "bytes | splash-header skrevet")
for y in range(0, H):
    print(f"{y:>3} " + "".join("#" if get(x, y) else "." for x in range(0, W, 1)))
