#!/usr/bin/env python3
"""HAHA asset pack (Momentum) - 128x64 splash som desktop-animasjon.
Encoder gjenbrukt fra ~/flipper-yeetuz-x-pack/gen_pack2.py (samme .bm-format).
"""
import os
from PIL import Image

W, H = 128, 64
B, Wt = 0, 255
HOME = os.path.expanduser("~")
PACK = f"{HOME}/flipper-haha-pack/asset_packs/HAHA"
ANIMS = os.path.join(PACK, "Anims")
ANIM = "ha_ha"
SRC = f"{HOME}/Nedlastinger/Paint_2026-11-01T12_59_41.952Z.png"
PREV = f"{HOME}/flipper-haha-pack/preview"
os.makedirs(os.path.join(ANIMS, ANIM), exist_ok=True)
os.makedirs(PREV, exist_ok=True)

def to_bm(img1):
    px = img1.load()
    out = bytearray([0x00])          # 0x00 = ukomprimert 1-bit
    for y in range(H):
        for bx in range(W // 8):
            byte = 0
            for i in range(8):
                if px[bx * 8 + i, y] == 0:      # svart -> bit 1
                    byte |= (1 << i)
            out.append(byte)
    return bytes(out)

im = Image.open(SRC).convert("L")
assert im.size == (W, H), im.size
b1 = im.convert("1", dither=Image.Dither.NONE)
data = to_bm(b1)
open(os.path.join(ANIMS, ANIM, "frame_0.bm"), "wb").write(data)

open(os.path.join(ANIMS, ANIM, "meta.txt"), "w").write(
    "Filetype: Flipper Animation\nVersion: 1\n\n"
    f"Width: {W}\nHeight: {H}\n\n"
    "Passive frames: 1\nActive frames: 0\n"
    "Frames order: 0\n"
    "Active cycles: 0\nFrame rate: 1\n"
    "Duration: 3600\nActive cooldown: 0\n\nBubble slots: 0\n")

open(os.path.join(ANIMS, "manifest.txt"), "w").write(
    "Filetype: Flipper Animation Manifest\nVersion: 1\n\n"
    f"Name: {ANIM}\nMin butthurt: 0\nMax butthurt: 18\n"
    "Min level: 1\nMax level: 30\nWeight: 10\n")

open(os.path.join(PACK, "NOTES.txt"), "w").write(
    "HAHA - HA HA HA + krone + glis, 128x64, 1 frame (statisk).\n"
    "Kilde: Paint_2026-11-01T12_59_41.952Z.png\n"
    "Generert av gen_pack.py i ~/flipper-haha-pack\n")

# preview + sanity: render .bm tilbake og sammenlign piksel for piksel
px = b1.load()
diff = 0
for y in range(H):
    for x in range(W):
        bit = (data[1 + y * (W // 8) + (x // 8)] >> (x % 8)) & 1
        if bool(bit) != (px[x, y] == 0):
            diff += 1
print("frame_0.bm:", len(data), "bytes | piksler som avviker:", diff, f"av {W*H}")
b1.convert("L").resize((W * 3, H * 3), Image.NEAREST).save(os.path.join(PREV, "ha_ha.png"))
print("preview:", os.path.join(PREV, "ha_ha.png"))
