#!/usr/bin/env python3
"""Bygg Momentum asset-pack 'Polsa' med flere soote dachs-animasjoner."""
import os
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H = 128, 64
PACK = os.path.expanduser("~/flipper-polsa-pack/asset_packs/Polsa/Anims")
PREV = os.path.expanduser("~/flipper-polsa-pack/preview")
os.makedirs(PACK, exist_ok=True)
os.makedirs(PREV, exist_ok=True)
B, Wt = 0, 255

FONT = FONT_Z = None
for p in ["/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
          "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]:
    if os.path.exists(p):
        FONT = ImageFont.truetype(p, 10); FONT_Z = ImageFont.truetype(p, 12); break


def outline(draw_fn):
    """draw_fn(d) tegner fylt svart silhuett -> returner lerret med ren kontur."""
    sil = Image.new("L", (W, H), Wt)
    draw_fn(ImageDraw.Draw(sil))
    eroded = sil.filter(ImageFilter.MaxFilter(5))
    canvas = Image.new("L", (W, H), Wt)
    sp, ep, cp = sil.load(), eroded.load(), canvas.load()
    for y in range(H):
        for x in range(W):
            if sp[x, y] == 0 and ep[x, y] == Wt:
                cp[x, y] = B
    return canvas


def name_tag(d):
    if FONT:
        try:
            bb = d.textbbox((0, 0), "PØLSA", font=FONT); tw = bb[2]-bb[0]
        except Exception:
            tw = 32
        d.text((W-tw-6, 2), "PØLSA", fill=B, font=FONT)


def to_bm(img1):
    px = img1.load(); out = bytearray([0x00])
    for y in range(H):
        for bx in range(W//8):
            byte = 0
            for i in range(8):
                if px[bx*8+i, y] == 0:
                    byte |= (1 << i)
            out.append(byte)
    return bytes(out)


def save_anim(name, imgs, frame_rate, duration):
    d = os.path.join(PACK, name); os.makedirs(d, exist_ok=True)
    pngs = []
    for i, im in enumerate(imgs):
        b1 = im.convert("1", dither=Image.Dither.NONE)
        with open(os.path.join(d, f"frame_{i}.bm"), "wb") as f:
            f.write(to_bm(b1))
        big = b1.convert("L").resize((W*3, H*3), Image.NEAREST)
        pngs.append(big.convert("P"))
    pngs[0].save(os.path.join(PREV, f"{name}.gif"), save_all=True,
                 append_images=pngs[1:], duration=int(1000/frame_rate), loop=0)
    with open(os.path.join(d, "meta.txt"), "w") as f:
        f.write(f"""Filetype: Flipper Animation
Version: 1

Width: {W}
Height: {H}

Passive frames: {len(imgs)}
Active frames: 0
Frames order: {' '.join(str(i) for i in range(len(imgs)))}
Active cycles: 0
Frame rate: {frame_rate}
Duration: {duration}
Active cooldown: 0

Bubble slots: 0
""")


# ---------- STAENDE POLSA (idle / glad) ----------
def standing_sil(tail_phase):
    def f(d):
        base = (102, 34); tips = {0:(116,42),1:(118,30),2:(114,19)}; tip = tips[tail_phase]
        d.line([base, tip], fill=B, width=6)
        d.ellipse([tip[0]-4, tip[1]-4, tip[0]+4, tip[1]+4], fill=B)
        d.ellipse([34, 28, 106, 52], fill=B)
        for lx in (44, 58, 84, 98):
            d.rounded_rectangle([lx, 46, lx+8, 58], radius=4, fill=B)
        d.ellipse([12, 12, 50, 48], fill=B)
        d.ellipse([4, 28, 26, 46], fill=B)
        d.ellipse([30, 10, 48, 44], fill=B)
    return f

def standing(tail_phase=1, blink=False, heart=False, tongue=False):
    c = outline(standing_sil(tail_phase)); d = ImageDraw.Draw(c)
    if blink:
        d.arc([24, 24, 34, 32], 200, 340, fill=B, width=2)
    else:
        d.ellipse([25, 23, 34, 32], fill=B); d.ellipse([30, 24, 33, 27], fill=Wt)
    d.ellipse([6, 33, 13, 40], fill=B); d.ellipse([7, 34, 9, 36], fill=Wt)
    d.arc([10, 36, 22, 46], 20, 150, fill=B, width=2)
    if tongue:
        d.rounded_rectangle([12, 42, 18, 50], radius=3, fill=B)
        d.line([(15, 44), (15, 49)], fill=Wt, width=1)
    d.arc([30, 14, 48, 42], 250, 360, fill=B, width=1)
    if heart:
        for hx, hy in [(30, 3), (58, 8)]:
            d.ellipse([hx, hy, hx+4, hy+4], fill=B); d.ellipse([hx+3, hy, hx+7, hy+4], fill=B)
            d.polygon([(hx, hy+3), (hx+7, hy+3), (hx+3, hy+8)], fill=B)
    name_tag(d)
    return c

# ---------- SOVENDE POLSA (Zzz) ----------
def sleeping_sil(d):
    # lav liggende kropp
    d.ellipse([22, 40, 104, 58], fill=B)
    # hode hviler til venstre
    d.ellipse([14, 30, 48, 56], fill=B)
    # snute hviler mot bakken
    d.ellipse([4, 42, 26, 57], fill=B)
    # slappore draperer
    d.ellipse([28, 28, 46, 52], fill=B)
    # hale-krok rundt hoyre side
    d.line([(100, 46), (112, 52)], fill=B, width=6)
    d.ellipse([108, 48, 116, 56], fill=B)

def sleeping(num_z=0):
    c = outline(sleeping_sil); d = ImageDraw.Draw(c)
    # lukket oye + smil
    d.arc([22, 38, 32, 46], 200, 340, fill=B, width=2)
    d.ellipse([6, 47, 12, 53], fill=B)          # nese
    d.arc([10, 48, 20, 55], 20, 150, fill=B, width=2)
    # Zzz stigende
    zs = [("z", 54, 26, 10), ("z", 64, 16, 12), ("Z", 76, 6, 14)]
    for i in range(num_z):
        ch, zx, zy, sz = zs[i]
        fz = ImageFont.truetype(FONT_Z.path, sz) if FONT_Z else None
        if fz:
            d.text((zx, zy), ch, fill=B, font=fz)
    name_tag(d)
    return c


# ====== BYGG ANIMASJONER ======
# 1) Rolig idle: logring + blunk
idle = [standing(1), standing(2), standing(1), standing(0), standing(1, blink=True), standing(2)]
save_anim("polsa_idle", idle, frame_rate=4, duration=3600)

# 2) Sovende: Zzz bygger seg opp
sleep = [sleeping(0), sleeping(1), sleeping(2), sleeping(3), sleeping(3)]
save_anim("polsa_sleep", sleep, frame_rate=2, duration=3600)

# 3) Glad: tunge ute + hjerter + rask logring
happy = [standing(2, tongue=True, heart=True), standing(0, tongue=True),
         standing(2, tongue=True, heart=True), standing(0, tongue=True)]
save_anim("polsa_happy", happy, frame_rate=5, duration=3600)

# ====== MANIFEST ======
def block(name, w):
    return f"""Name: {name}
Min butthurt: 0
Max butthurt: 14
Min level: 1
Max level: 3
Weight: {w}
"""
with open(os.path.join(PACK, "manifest.txt"), "w") as f:
    f.write("Filetype: Flipper Animation Manifest\nVersion: 1\n\n")
    f.write(block("polsa_idle", 8) + "\n")
    f.write(block("polsa_sleep", 4) + "\n")
    f.write(block("polsa_happy", 5) + "\n")

print("Pakke bygget:")
for root, dirs, files in os.walk(os.path.expanduser("~/flipper-polsa-pack/asset_packs")):
    for fn in sorted(files):
        print("  ", os.path.join(root, fn).replace(os.path.expanduser("~"), "~"))
