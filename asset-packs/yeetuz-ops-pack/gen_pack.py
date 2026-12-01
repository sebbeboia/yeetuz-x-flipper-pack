#!/usr/bin/env python3
"""
Bygg Momentum asset-pack 'YEETUZ-OPS' - operator/hacker-tema, 6 animasjoner.
.bm-format: 0x00 (ukomprimert) + LSB=venstre piksel + 1=svart  (bevist pipeline).
Ingen hardware noedvendig - rent passive dashboard-animasjoner.
"""
import os, math, random
from PIL import Image, ImageDraw, ImageFont

W, H = 128, 64
ROOT = os.path.expanduser("~/flipper-yeetuz-ops-pack/asset_packs/YEETUZ-OPS/Anims")
PREV = os.path.expanduser("~/flipper-yeetuz-ops-pack/preview")
os.makedirs(ROOT, exist_ok=True); os.makedirs(PREV, exist_ok=True)
B, Wt = 0, 255
random.seed(1337)

# ---------- fonter ----------
def _find(*names):
    base = "/usr/share/fonts/truetype/dejavu/"
    for n in names:
        if os.path.exists(base + n): return base + n
    return None
F_BOLD = _find("DejaVuSans-Bold.ttf")
F_MONO = _find("DejaVuSansMono-Bold.ttf", "DejaVuSansMono.ttf")
def font(path, size): return ImageFont.truetype(path, size) if path else ImageFont.load_default()
def ctext(d, cx, y, s, f, fill=B):
    try: bb = d.textbbox((0, 0), s, font=f); tw = bb[2]-bb[0]
    except Exception: tw = len(s)*6
    d.text((cx - tw//2, y), s, fill=fill, font=f)

# ---------- .bm encoder (bevist) ----------
def to_bm(img1):
    px = img1.load(); out = bytearray([0x00])
    for y in range(H):
        for bx in range(W//8):
            byte = 0
            for i in range(8):
                if px[bx*8+i, y] == 0: byte |= (1 << i)
            out.append(byte)
    return bytes(out)

def save_anim(name, imgs, frame_rate, duration=3600):
    d = os.path.join(ROOT, name); os.makedirs(d, exist_ok=True)
    for old in os.listdir(d):
        if old.endswith(".bm"): os.remove(os.path.join(d, old))
    pngs = []
    for i, im in enumerate(imgs):
        b1 = im.convert("1", dither=Image.Dither.NONE)
        with open(os.path.join(d, f"frame_{i}.bm"), "wb") as f: f.write(to_bm(b1))
        pngs.append(b1.convert("L").resize((W*3, H*3), Image.NEAREST).convert("P"))
    pngs[0].save(os.path.join(PREV, f"{name}.gif"), save_all=True,
                 append_images=pngs[1:], duration=int(1000/frame_rate), loop=0)
    with open(os.path.join(d, "meta.txt"), "w") as f:
        f.write("Filetype: Flipper Animation\nVersion: 1\n\n"
                f"Width: {W}\nHeight: {H}\n\n"
                f"Passive frames: {len(imgs)}\nActive frames: 0\n"
                f"Frames order: {' '.join(str(i) for i in range(len(imgs)))}\n"
                f"Active cycles: 0\nFrame rate: {frame_rate}\n"
                f"Duration: {duration}\nActive cooldown: 0\n\nBubble slots: 0\n")

def blank():
    im = Image.new("L", (W, H), Wt); return im, ImageDraw.Draw(im)

def glitch(d, im, n=2):
    for _ in range(n):
        y0 = random.randint(4, H-10); bh = random.randint(2, 5)
        dx = random.choice([-6, -4, 4, 6])
        band = im.crop((0, y0, W, y0+bh))
        im.paste(Wt, (0, y0, W, y0+bh)); im.paste(band, (dx, y0))

# ============ 1) BOOT - terminal boot-logg ============
fmono = font(F_MONO, 9) if F_MONO else font(F_BOLD, 9)
fbig  = font(F_BOLD, 15)
BOOT_LINES = ["> init yeetuz-x", "> load modules   OK", "> radios up      OK",
              "> scope lock     OK", "> arming ops     OK"]
def boot_frames():
    frames = []; full = "\n".join(BOOT_LINES); total = len(full)
    # typewriter reveal
    for n in range(0, total+1, 3):
        im, d = blank(); shown = full[:n]
        for li, line in enumerate(shown.split("\n")):
            d.text((3, 2+li*10), line, fill=B, font=fmono)
        # typing-cursor
        rows = shown.split("\n"); cy = 2+(len(rows)-1)*10
        try: cw = d.textbbox((0,0), rows[-1], font=fmono)[2]
        except Exception: cw = len(rows[-1])*6
        d.rectangle([3+cw, cy+1, 3+cw+4, cy+9], fill=B)
        frames.append(im)
    # ferdig: "SYSTEM READY" med blokk-cursor som blinker
    for k in range(6):
        im, d = blank()
        for li, line in enumerate(BOOT_LINES): d.text((3, 2+li*10), line, fill=B, font=fmono)
        d.line([(0, H-18), (W, H-18)], fill=B)
        ctext(d, W//2-6, H-15, "SYSTEM READY", fmono)
        if k % 2 == 0: d.rectangle([W-18, H-15, W-12, H-6], fill=B)
        frames.append(im)
    return frames
save_anim("ops_boot", boot_frames(), frame_rate=12)

# ============ 2) MATRIX - regn som avsloerer YEETUZ-X ============
COLS = list(range(2, W, 9))
streams = {x: {"y": random.randint(0, H), "len": random.randint(6, 13),
               "chars": [random.choice("01#*<>/\\$%") for _ in range(22)]} for x in COLS}
def matrix_frame(step):
    im, d = blank()
    for x in COLS:
        s = streams[x]; head = s["y"] + step*6
        for k in range(s["len"]):
            yy = (head - k*7) % (H+14) - 7
            if 0 <= yy < H:
                ch = s["chars"][(step+k) % len(s["chars"])]
                d.text((x, yy), ch, fill=B, font=fmono)
    d.rectangle([2, 20, W-3, 44], fill=Wt, outline=B, width=2)
    ctext(d, W//2, 24, "YEETUZ-X", fbig)
    return im
save_anim("ops_matrix", [matrix_frame(i) for i in range(16)], frame_rate=10)

# ============ 3) RADAR - sveip med blips ============
fr = font(F_MONO, 8) if F_MONO else font(F_BOLD, 8)
CX, CY, R = 64, 36, 25
BLIPS = [(0.6, 40), (0.3, 150), (0.85, 250), (0.45, 320)]
def radar_frame(i, n):
    im, d = blank()
    for rr in (R, int(R*0.66), int(R*0.33)):
        d.ellipse([CX-rr, CY-rr, CX+rr, CY+rr], outline=B)
    d.line([(CX-R, CY), (CX+R, CY)], fill=B); d.line([(CX, CY-R), (CX, CY+R)], fill=B)
    ang = (360/n)*i
    d.line([(CX, CY), (CX + R*math.cos(math.radians(ang)), CY + R*math.sin(math.radians(ang)))], fill=B, width=2)
    for frac, bang in BLIPS:
        bx = CX + R*frac*math.cos(math.radians(bang)); by = CY + R*frac*math.sin(math.radians(bang))
        rad = 3 if abs((ang % 360)-bang) < 30 else 1
        d.ellipse([bx-rad, by-rad, bx+rad, by+rad], fill=B)
    ctext(d, 24, 2, "SCANNING", fr); d.text((W-34, 2), f"{i*8 % 100:02d}%", fill=B, font=fr)
    ctext(d, W//2, H-10, "YEETUZ-X", fr)
    return im
save_anim("ops_radar", [radar_frame(i, 14) for i in range(14)], frame_rate=12)

# ============ 4) WIFI SCAN - ekspanderende buer + signalstolper ============
def wifi_frame(i, n):
    im, d = blank()
    ox, oy = 30, H-10                                  # "ruter" nede til venstre
    d.rectangle([ox-6, oy-2, ox+6, oy+4], fill=B)      # boks
    d.line([(ox, oy-2), (ox, oy-8)], fill=B)           # antenne
    for a in range(3):                                 # 3 buer som pulserer utover
        phase = (i + a*2) % 9
        rr = 6 + phase*4
        if rr < 46:
            d.arc([ox-rr, oy-rr, ox+rr, oy+rr], 250, 350, fill=B)
    bars = (i % 5) + 1                                 # signalstolper hoeyre
    for b in range(5):
        bh = 4 + b*4; x = W-34 + b*6
        fillc = B if b < bars else Wt
        d.rectangle([x, oy-bh, x+4, oy], outline=B, fill=fillc)
    ctext(d, W//2+6, 3, "WIFI SCAN", fr)
    d.text((W-40, 16), f"APs:{(i % 9)+1:02d}", fill=B, font=fr)
    return im
save_anim("ops_wifi", [wifi_frame(i, 18) for i in range(18)], frame_rate=10)

# ============ 5) CRACK - fremdriftslinje + hex, ender ACCESS GRANTED ============
fh = font(F_MONO, 8) if F_MONO else font(F_BOLD, 8)
def hexrow(seed):
    random.seed(seed); return " ".join(f"{random.randint(0,255):02X}" for _ in range(11))
def crack_frames():
    frames = []; steps = 14
    for i in range(steps):
        im, d = blank()
        ctext(d, W//2, 2, "CRACKING KEY", fmono)
        for r in range(3): d.text((3, 16+r*9), hexrow(i*7+r), fill=B, font=fh)
        bx0, bx1, by = 6, W-6, 54
        d.rectangle([bx0, by, bx1, by+7], outline=B)
        fillw = int((bx1-bx0-2)*(i/(steps-1)))
        d.rectangle([bx0+1, by+1, bx0+1+fillw, by+6], fill=B)
        d.text((W-30, 44), f"{int(100*i/(steps-1)):3d}%", fill=B, font=fh)
        frames.append(im)
    for k in range(6):                                 # ACCESS GRANTED-blink (invertert boks)
        im, d = blank()
        if k % 2 == 0:                                  # "paa": fylt boks, hvit tekst, 2 linjer
            d.rectangle([3, 12, W-3, 52], fill=B)
            ctext(d, W//2, 16, "ACCESS",  fbig, fill=Wt)
            ctext(d, W//2, 33, "GRANTED", fbig, fill=Wt)
        else:                                           # "av": tom ramme, svart tekst
            d.rectangle([3, 12, W-3, 52], outline=B, width=2)
            ctext(d, W//2, 16, "ACCESS",  fbig, fill=B)
            ctext(d, W//2, 33, "GRANTED", fbig, fill=B)
        frames.append(im)
    return frames
save_anim("ops_crack", crack_frames(), frame_rate=8)

# ============ 6) SKULL - operator-skalle m/ blink + glitch ============
fs = font(F_MONO, 9) if F_MONO else font(F_BOLD, 9)
def skull_frame(eyes=True, gl=False):
    im, d = blank(); scx = 64
    d.ellipse([scx-22, 4, scx+22, 42], fill=B)
    d.rectangle([scx-12, 36, scx+12, 50], fill=B)
    d.ellipse([scx-16, 48, scx+16, 54], fill=B)
    if eyes:
        d.ellipse([scx-16, 16, scx-4, 30], fill=Wt); d.ellipse([scx+4, 16, scx+16, 30], fill=Wt)
        d.ellipse([scx-12, 20, scx-8, 26], fill=B);  d.ellipse([scx+8, 20, scx+12, 26], fill=B)
    else:
        d.rectangle([scx-16, 20, scx-4, 26], fill=Wt); d.rectangle([scx+4, 20, scx+16, 26], fill=Wt)
    d.polygon([(scx-2, 30), (scx+2, 30), (scx, 36)], fill=Wt)
    for tx in range(scx-10, scx+11, 5): d.line([(tx, 40), (tx, 50)], fill=Wt, width=1)
    ctext(d, scx, H-10, "OPERATOR", fs)
    if gl: glitch(d, im, 2)
    return im
skull = [skull_frame(True), skull_frame(True), skull_frame(False),
         skull_frame(True, gl=True), skull_frame(True), skull_frame(False)]
save_anim("ops_skull", skull, frame_rate=4)

# ============ MANIFEST (alle 6 med vekter) ============
def block(name, weight):
    return (f"Name: {name}\nMin butthurt: 0\nMax butthurt: 18\n"
            f"Min level: 1\nMax level: 30\nWeight: {weight}\n")
ANIMS = [("ops_boot", 8), ("ops_matrix", 10), ("ops_radar", 8),
         ("ops_wifi", 8), ("ops_crack", 7), ("ops_skull", 6),
         ("tarot_death", 8),   # bygget av ~/flipper-tarot-death/build.py
         ("noface", 8)]        # bygget av ~/flipper-noface/build.py
with open(os.path.join(ROOT, "manifest.txt"), "w") as f:
    f.write("Filetype: Flipper Animation Manifest\nVersion: 1\n\n")
    for name, w in ANIMS: f.write(block(name, w) + "\n")

# ---------- ASCII sanity-preview av frame 0 ----------
def ascii_preview(name):
    data = open(os.path.join(ROOT, name, "frame_0.bm"), "rb").read()[1:]
    print(f"\n--- {name} frame_0 ---")
    for y in range(0, H, 4):
        row = "".join("#" if (data[y*(W//8)+x//8] >> (x % 8)) & 1 else " " for x in range(0, W, 2))
        print(row)
for name, _ in ANIMS: ascii_preview(name)
print("\nPakke bygget under:", os.path.dirname(ROOT).replace(os.path.expanduser("~"), "~"))
for root, _, files in os.walk(os.path.dirname(ROOT)):
    for fn in sorted(files):
        print("  ", os.path.join(root, fn).replace(os.path.expanduser("~"), "~"))
