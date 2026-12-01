#!/usr/bin/env python3
"""Levende 'skurr': 6 frames med tracking-feil som flytter seg.
frame_0 = identisk med splash-versjonen (samme faste tear-sett) saa FAP-en
og pakken viser samme bilde. Frames 1-5 randomiseres med faste seeds.
"""
import os, random
from PIL import Image

W, H = 128, 64
SRC = os.path.expanduser("~/Nedlastinger/Paint_2026-11-01T12_59_41.952Z.png")
OUT = os.path.expanduser("~/flipper-haha-pack")
FRAMES = 6
FPS = 8

def base_canvas():
    im = Image.open(SRC).convert("L")
    bw = im.point(lambda p: 0 if p < 128 else 255, "1")
    px = bw.load()

    def get(x, y):  return px[x, y] == 0
    def put(x, y, black=True):
        if 1 <= x <= W - 2 and 1 <= y <= H - 2:
            px[x, y] = 0 if black else 255
    def hspan(y, x0, x1, black=True):
        for x in range(x0, x1 + 1): put(x, y, black)
    def clear(x0, y0, x1, y1):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1): put(x, y, False)

    # '$' ut, 9mm-patron inn
    clear(8, 1, 32, 62)
    cx = 20
    for y in range(3, 23):
        t = (y - 3) / 19
        half = max(1, int(round(1 + 7 * (t ** 0.62))))
        hspan(y, cx - half, cx + half - 1)
    hspan(23, cx - 8, cx + 7)
    for y in range(24, 51): hspan(y, cx - 8, cx + 7)
    for y in range(51, 54): hspan(y, cx - 6, cx + 5)
    for y in range(54, 57): hspan(y, cx - 9, cx + 8)
    for y in range(57, 61): hspan(y, cx - 8, cx + 7)
    hspan(23, cx - 8, cx + 7, black=False)
    for y in range(26, 49): put(16, y, black=False)
    for x in range(cx - 4, cx + 3): put(x, 58, black=False)

    hspan(0, 0, W - 1); hspan(H - 1, 0, W - 1)
    for y in range(H):
        put(0, y); put(W - 1, y)
    return bw, get, put

X0, X1, Y0, Y1 = 33, 126, 2, 61

def snapshot(get):
    return {(x, y): get(x, y) for y in range(Y0, Y1 + 1) for x in range(X0, X1 + 1)}

def glitch(get, put, tears, dropouts):
    base = snapshot(get)
    for y0, height, dx in tears:
        for y in range(y0, y0 + height):
            row = [(x, base[(x, y)]) for x in range(X0, X1 + 1) if (x, y) in base]
            for x, _ in row:
                put(x, y, False)
            for x, v in row:
                if X0 <= x + dx <= X1:
                    put(x + dx, y, v)
    for y, x0, n in dropouts:
        for x in range(x0, x0 + n):
            put(x, y, False)

def to_bm(get):
    data = bytearray([0x00])
    for y in range(H):
        for bx in range(W // 8):
            b = 0
            for i in range(8):
                if get(bx * 8 + i, y): b |= (1 << i)
            data.append(b)
    return bytes(data)

# frame 0 = nøyaktig samme som splash
TEARS0 = ((5, 1, 3), (9, 2, 2), (18, 1, -3), (26, 1, -2), (30, 1, 2),
          (34, 2, 3), (43, 1, -2), (49, 1, 2), (52, 2, -2), (56, 1, 3), (60, 1, 2))
DROPS0 = ((19, 97, 4), (44, 61, 3), (31, 112, 4))

# hvor kraftig hver frame skurrer: (antall tear-bånd, maks dx)
PLAN = [None, (7, 2), (13, 4), (3, 1), (10, 3), (5, 2)]

os.makedirs(f"{OUT}/asset_packs/HAHA/Anims/ha_ha", exist_ok=True)
os.makedirs(f"{OUT}/preview", exist_ok=True)
gifs = []

for f in range(FRAMES):
    bw, get, put = base_canvas()
    if f == 0:
        glitch(get, put, TEARS0, DROPS0)
    else:
        rng = random.Random(1000 + f)
        n, maxdx = PLAN[f]
        rows = rng.sample(range(Y0 + 1, Y1 - 1), n)
        tears = []
        for y in rows:
            tears.append((y, rng.choice((1, 1, 2)), rng.choice((-maxdx, -1, 1, maxdx, 2, -2))))
        tears.sort()
        drops = []
        for _ in range(rng.randint(2, 4)):
            drops.append((rng.randrange(Y0 + 2, Y1 - 1), rng.randrange(X0, X1 - 5), rng.randint(3, 6)))
        glitch(get, put, tears, drops)
    data = to_bm(get)
    open(f"{OUT}/asset_packs/HAHA/Anims/ha_ha/frame_{f}.bm", "wb").write(data)
    gifs.append(bw.convert("L").resize((W * 3, H * 3), Image.NEAREST))
    print(f"frame_{f}.bm: {len(data)} b")

gifs[0].save(f"{OUT}/preview/ha_ha_anim.gif", save_all=True, append_images=gifs[1:],
             duration=int(1000 / FPS), loop=0, optimize=False)

open(f"{OUT}/asset_packs/HAHA/Anims/ha_ha/meta.txt", "w").write(
    "Filetype: Flipper Animation\nVersion: 1\n\n"
    f"Width: {W}\nHeight: {H}\n\n"
    f"Passive frames: {FRAMES}\nActive frames: 0\n"
    f"Frames order: {' '.join(str(i) for i in range(FRAMES))}\n"
    "Active cycles: 0\n"
    f"Frame rate: {FPS}\n"
    "Duration: 3600\nActive cooldown: 0\n\nBubble slots: 0\n")

open(f"{OUT}/asset_packs/HAHA/NOTES.txt", "w").write(
    'HAHA - "$ HA HA HA" 128x64.\n'
    "Endret: '$' erstattet av 9mm-patron, HA HA-teksten har tracking-feil (levende skurr).\n"
    f"{FRAMES} frames @ {FPS} fps: tear-bandene flytter seg frame for frame.\n"
    "frame_0 er identisk med splashen i bad_bluetooth.fap.\n"
    "Generert av gen_anim.py i ~/flipper-haha-pack\n")
print("meta.txt:", FRAMES, "frames @", FPS, "fps | preview: preview/ha_ha_anim.gif")
