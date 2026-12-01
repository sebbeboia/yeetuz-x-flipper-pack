#!/usr/bin/env python3
"""NO FACE / NO CASE — animate the user's own 128x64 pixel art without altering the rest frame.

Effects (all derived from elements already in the art):
  sparkles twinkle, eye holes blink, mouth "talks", knife glint runs to the tip,
  the X-box rattles (its speed dashes flicker), bullet tip gleams, one glitch frame.
Output: Momentum anim `noface` in the YEETUZ-OPS pack + preview GIF/PNG.
"""
import os
import numpy as np
from PIL import Image

W, H = 128, 64
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.expanduser("~/Skrivebord/flipper graphics/Paint_2026-11-02T23_33_54.016Z.png")
PACK = os.path.expanduser("~/flipper-yeetuz-ops-pack/asset_packs/YEETUZ-OPS/Anims")
NAME = "noface"
FPS = 4

BASE = np.asarray(Image.open(SRC).convert("L")) < 128          # True = black
assert BASE.shape == (H, W)

# --- element geometry (measured from the art's connected components)
EYES = [(57, 62, 18, 27), (57, 62, 36, 45)]          # white teardrop holes (x0,x1,y0,y1)
MOUTH = (76, 81, 26, 36)                             # white oval hole
SPARKLES = [(4, 4), (92, 4), (82, 10), (18, 56)]     # top-left of each 4x4 "x"
KNIFE_IN = (4, 9, 22, 50)                            # knife blade interior (white)
BOX = (77, 87, 52, 61)                               # the X-box
DASHES = [(86, 87, 47, 50), (72, 75, 52, 53), (91, 94, 56, 57), (72, 75, 58, 61), (90, 93, 60, 61)]
BULLET_TIP = (68, 74, 6, 9)                          # solid black tip area


def holes(img, box):
    x0, x1, y0, y1 = box
    sub = BASE[y0:y1 + 1, x0:x1 + 1]
    return [(x0 + x, y0 + y) for y, x in zip(*np.where(~sub))]


def blink(img, level):
    """level 1 = slit (only centre columns stay open), 2 = shut."""
    for box in EYES:
        for x, y in holes(img, box):
            if level == 2 or x not in (59, 60):
                img[y, x] = True


PUPIL_HOME = [(59, 21), (59, 40)]      # top-left of the 2x2 pupil, per eye (centred in the hole)
LOOK = {"C": (0, 0), "L": (-2, 0), "R": (2, 0), "U": (0, -2), "D": (0, 2),
        "UL": (-1, -2), "UR": (1, -2), "DL": (-2, 1), "DR": (2, 1)}


def pupils(img, direction):
    """Draw a 2x2 pupil in each eye hole, pushed toward `direction` but kept fully inside the hole."""
    dx, dy = LOOK[direction]
    for (hx, hy) in PUPIL_HOME:
        best = None
        # try the wanted offset first, then the nearest offsets that still fit
        cands = sorted(((ox, oy) for ox in range(-3, 4) for oy in range(-3, 4)),
                       key=lambda o: (o[0] - dx) ** 2 + (o[1] - dy) ** 2)
        for ox, oy in cands:
            px_ = [(hx + ox + i, hy + oy + j) for i in (0, 1) for j in (0, 1)]
            if all(not BASE[y, x] for x, y in px_):
                best = px_; break
        for x, y in best:
            img[y, x] = True


def talk(img):
    for x, y in holes(img, MOUTH):
        if x not in (78, 79):
            img[y, x] = True


def sparkle(img, i, state):
    """state 0 = normal x, 1 = small (centre only), 2 = big (x with longer arms)."""
    x, y = SPARKLES[i]
    if state == 1:
        img[y:y + 4, x:x + 4] = False
        img[y + 1:y + 3, x + 1:x + 3] = True
    elif state == 2:
        for dx, dy in ((-1, -1), (4, -1), (-1, 4), (4, 4)):
            if not BASE[y + dy, x + dx]:
                img[y + dy, x + dx] = True


def knife_glint(img, y):
    """Short diagonal gleam inside the blade interior at row y."""
    x0, x1, _, _ = KNIFE_IN
    for dx, dy in ((0, 0), (1, -1), (2, -2), (3, -3)):
        xx, yy = 5 + dx, y + dy
        if x0 <= xx <= x1 and not BASE[yy, xx]:
            img[yy, xx] = True


def tip_flash(img):
    """Small 4-point star next to the knife tip."""
    cx, cy = 14, 58
    for dx, dy in ((0, 0), (-1, 0), (1, 0), (0, -1), (0, 1), (-2, 0), (2, 0), (0, -2), (0, 2)):
        if not BASE[cy + dy, cx + dx]:
            img[cy + dy, cx + dx] = True


def box_shake(img, dx):
    x0, x1, y0, y1 = BOX
    patch = BASE[y0:y1 + 1, x0:x1 + 1].copy()
    img[y0:y1 + 1, x0:x1 + 1] = False
    img[y0:y1 + 1, x0 + dx:x1 + 1 + dx] |= patch
    # speed dashes: the side opposite the motion fades
    for (a, b, c, d) in DASHES:
        if (dx > 0 and a < x0) or (dx < 0 and a > x1):
            img[c:d + 1, a:b + 1] = False


def bullet_gleam(img, x):
    x0, x1, y0, y1 = BULLET_TIP
    for y in range(y0, y1 + 1):
        xx = x + (1 if y >= 8 else 0)
        if x0 <= xx <= x1 + 1 and BASE[y, xx]:
            img[y, xx] = False


PROJ = [(x, y) for y in range(5, 11) for x in range(67, 77) if BASE[y, x]]   # the bullet head
CASING = (53, 70, 4, 11)


def _clear_proj(img):
    for x, y in PROJ:
        img[y, x] = False


def _draw_proj(img, dx, halo):
    pts = [(x + dx, y) for x, y in PROJ if 1 <= x + dx <= W - 2]
    if not pts:
        return
    if halo:   # white outline so it reads in front of the letters it passes
        for x, y in pts:
            img[max(y - 1, 1):y + 2, max(x - 1, 1):min(x + 2, W - 1)] = False
    for x, y in pts:
        img[y, x] = True


def shot(img, state, arg=0):
    """Bullet firing. states: fire (recoil+flash), fly dx, smoke n, empty, reload dx."""
    if state == "reload":
        _clear_proj(img); _draw_proj(img, arg, halo=False); return
    _clear_proj(img)
    if state == "fire":
        x0, x1, y0, y1 = CASING            # recoil: casing kicks back 1px
        patch = img[y0:y1 + 1, x0:x1 + 1].copy()
        img[y0:y1 + 1, x0:x1 + 1] = False
        img[y0:y1 + 1, x0 - 1:x1] |= patch
        for x, y in ((71, 7), (71, 8), (72, 6), (72, 9), (73, 7), (73, 8), (72, 4), (72, 11),
                     (74, 5), (74, 10), (75, 7), (75, 8), (76, 3), (76, 12)):
            img[y, x] = True               # muzzle flash
        _draw_proj(img, 8, halo=True)
    elif state == "fly":
        _draw_proj(img, arg, halo=True)
        tail = 67 + arg
        for y in (6, 9):                   # speed lines behind the bullet
            for x in range(tail - 9, tail - 2):
                if 71 <= x <= W - 2 and (x - tail) % 4 != 0:
                    img[y, x] = True
    elif state == "smoke":
        puffs = ([(71, 6), (72, 8), (71, 9), (73, 7), (74, 5), (73, 10)],
                 [(73, 5), (75, 7), (74, 10), (76, 8), (77, 4)])[arg]
        for x, y in puffs:
            img[y, x] = True
    # "empty": just the open casing


def _text_mask():
    """NO FACE / NO CASE letters: black pixels that are not the thick mask blob nor any other element.
    The letters touch the mask in places, so the blob is found by a 5x5 opening (strokes are <=4px)."""
    from scipy import ndimage as ndi
    opened = ndi.binary_opening(BASE, np.ones((5, 5)))
    blob = ndi.binary_dilation(opened, np.ones((3, 3))) & BASE
    ex = np.zeros_like(BASE)
    for (x0, x1, y0, y1) in [(0, W - 1, 0, 0), (0, W - 1, H - 1, H - 1), (0, 0, 0, H - 1), (W - 1, W - 1, 0, H - 1),
                             (2, 13, 16, 55), (8, 10, 16, 16), (14, 19, 42, 44),        # knife + shine dashes
                             (53, 76, 4, 11), (58, 71, 54, 61), (77, 87, 52, 61)] + \
                            [(x, x + 3, y, y + 3) for x, y in SPARKLES] + DASHES:
        ex[y0:y1 + 1, x0:x1 + 1] = True
    text = BASE & ~blob & ~ex
    resid = BASE & ~text & ~opened                 # junction stubs where letters meet the mask
    for _ in range(2):
        text |= ndi.binary_dilation(text, np.ones((3, 3))) & resid
    return text


TEXT = _text_mask()


def text_off(img):
    img[TEXT] = False


def glitch(img):
    out = img.copy()
    for (y0, y1, dx) in ((14, 17, 3), (30, 31, -2), (44, 47, 2)):
        out[y0:y1 + 1, 1:W - 1] = np.roll(img[y0:y1 + 1, 1:W - 1], dx, axis=1)
    img[:] = out


# --- timeline: each step = list of effects; identical steps share one .bm
#     pupils look at whatever is happening; ("look", dir) — default "C"; blinking hides them
STEPS = [
    [], [],
    # look around
    [("look", "L")], [("look", "L")], [], [("look", "R")], [("look", "R")], [],
    [("look", "U")], [("look", "D")], [],
    # text flicker
    [("text",)], [], [("text",)], [], [],
    [("sp", 0, 1)], [("sp", 0, 2), ("sp", 1, 1)], [("sp", 1, 2), ("sp", 2, 1), ("look", "UR")],
    [("sp", 2, 2), ("sp", 3, 1), ("look", "DL")], [("sp", 3, 2), ("look", "DL")], [],
    [("blink", 1)], [("blink", 2)], [("blink", 1)], [], [],
    # knife glint: eyes follow it down to the tip
    [("knife", 26), ("look", "L")], [("knife", 34), ("look", "L")], [("knife", 42), ("look", "DL")],
    [("knife", 49), ("look", "DL")], [("flash",), ("look", "DL")], [("look", "DL")], [],
    # box rattles: eyes snap down-right
    [("talk",), ("box", 1), ("look", "DR")], [("box", -1), ("look", "DR")],
    [("talk",), ("box", 1), ("look", "DR")], [("box", -1), ("look", "DR")], [],
    # bullet gleam: eyes glance up
    [("bullet", 68), ("look", "U")], [("bullet", 70), ("look", "UR")], [("bullet", 72), ("look", "UR")],
    [("bullet", 74), ("look", "UR")], [],
    # the bullet fires: flash + recoil, flies off screen, smoke, empty casing, reload
    [("look", "UR")], [("shot", "fire"), ("look", "UR")],
    [("shot", "fly", 20), ("look", "R")], [("shot", "fly", 34), ("look", "R")],
    [("shot", "fly", 48), ("look", "R")], [("shot", "fly", 60), ("look", "R")],
    [("shot", "smoke", 0), ("look", "R")], [("shot", "smoke", 1), ("look", "R")],
    [("shot", "empty"), ("look", "UR")], [("shot", "empty"), ("look", "UR")],
    [("blink", 1), ("shot", "empty")], [("shot", "empty"), ("look", "UR")],
    [("shot", "reload", 9), ("look", "UR")], [("shot", "reload", 4), ("look", "UR")],
    [("shot", "reload", 1), ("look", "UR")], [], [],
    # shifty side-eye, glitch, blink
    [("look", "L")], [("look", "R")], [("look", "L")], [],
    [("text",)], [("glitch",)], [("text",)], [], [],
    [("blink", 1)], [("blink", 2)], [("blink", 1)], [],
    # slow text blink to close the loop
    [("text",)], [("text",)], [], [], [("text",)], [("text",)], [], [],
]


def make(step):
    img = BASE.copy()
    if not any(e[0] == "blink" for e in step):
        look = next((e[1] for e in step if e[0] == "look"), "C")
        pupils(img, look)
    for e in step:
        k = e[0]
        if k == "sp": sparkle(img, e[1], e[2])
        elif k == "blink": blink(img, e[1])
        elif k == "talk": talk(img)
        elif k == "knife": knife_glint(img, e[1])
        elif k == "flash": tip_flash(img)
        elif k == "box": box_shake(img, e[1])
        elif k == "bullet": bullet_gleam(img, e[1])
        elif k == "shot": shot(img, *e[1:])
        elif k == "text": text_off(img)
        elif k == "glitch": glitch(img)
    # the outer border is sacred
    img[0, :] = img[-1, :] = img[:, 0] = img[:, -1] = True
    return img


def to_bm(img):
    out = bytearray([0x00])
    for y in range(H):
        for bx in range(W // 8):
            byte = 0
            for i in range(8):
                if img[y, bx * 8 + i]:
                    byte |= 1 << i
            out.append(byte)
    return bytes(out)


uniq, order = [], []
for st in STEPS:
    im = make(st)
    for i, u in enumerate(uniq):
        if np.array_equal(u, im):
            order.append(i); break
    else:
        uniq.append(im); order.append(len(uniq) - 1)

# rest frame = original art + centred pupils only (nothing else touched)
_diff = uniq[0] != BASE
_eyes = np.zeros_like(BASE)
for (x0, x1, y0, y1) in EYES:
    _eyes[y0:y1 + 1, x0:x1 + 1] = True
assert not (_diff & ~_eyes).any() and _diff.sum() == 8, "rest frame may only add the two pupils"

d = os.path.join(PACK, NAME)
os.makedirs(d, exist_ok=True)
for f in os.listdir(d):
    if f.endswith(".bm"):
        os.remove(os.path.join(d, f))
for i, im in enumerate(uniq):
    with open(os.path.join(d, f"frame_{i}.bm"), "wb") as fh:
        fh.write(to_bm(im))
with open(os.path.join(d, "meta.txt"), "w") as fh:
    fh.write("Filetype: Flipper Animation\nVersion: 1\n\n"
             f"Width: {W}\nHeight: {H}\n\n"
             f"Passive frames: {len(order)}\nActive frames: 0\n"
             f"Frames order: {' '.join(map(str, order))}\n"
             f"Active cycles: 0\nFrame rate: {FPS}\n"
             "Duration: 3600\nActive cooldown: 0\n\nBubble slots: 0\n")

man = os.path.join(PACK, "manifest.txt")
if f"Name: {NAME}\n" not in open(man).read():
    with open(man, "a") as fh:
        fh.write(f"\nName: {NAME}\nMin butthurt: 0\nMax butthurt: 18\n"
                 "Min level: 1\nMax level: 30\nWeight: 8\n")

# previews: GIF (real timing) + contact sheet of unique frames
def pil(im, s):
    return Image.fromarray(np.where(im, 0, 255).astype(np.uint8)).resize((W * s, H * s), Image.NEAREST)

g = [pil(uniq[i], 3).convert("P") for i in order]
g[0].save(os.path.join(HERE, f"{NAME}.gif"), save_all=True, append_images=g[1:],
          duration=1000 // FPS, loop=0)
cols = 4; rows = (len(uniq) + cols - 1) // cols
sheet = Image.new("L", (cols * (W * 2 + 6), rows * (H * 2 + 6)), 128)
for i, im in enumerate(uniq):
    sheet.paste(pil(im, 2), ((i % cols) * (W * 2 + 6), (i // cols) * (H * 2 + 6)))
sheet.save(os.path.join(HERE, "frames_sheet.png"))
print(f"{NAME}: {len(uniq)} unique frames, {len(order)} steps @ {FPS}fps "
      f"({len(order) / FPS:.1f}s loop) -> {d}")
