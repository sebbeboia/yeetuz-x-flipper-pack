from PIL import Image, ImageDraw
W,H=128,64
im = Image.new('1',(W,H),1); d=ImageDraw.Draw(im)
def pset(x,y):
    if 0<=x<W and 0<=y<H: d.point((x,y),0)
def hspan(y,x0,x1):
    for x in range(x0,x1+1): pset(x,y)
cx=20
# prosjektil (ogive)
for y in range(4,23):
    t=(y-4)/18
    half=int(round(1+7*(abs(t)**0.62)))
    hspan(y, cx-half, cx+half-1)
# hylsemunn
hspan(23, cx-8, cx+7)
# hylsekropp
for y in range(24,51): hspan(y, cx-8, cx+7)
# utdragerspor
for y in range(51,54): hspan(y, cx-6, cx+5)
# rim
for y in range(54,57): hspan(y, cx-9, cx+8)
# bunn
for y in range(57,60): hspan(y, cx-8, cx+7)
px=im.load()
# hvite detaljer
for y in range(24,50): px[15,y]=1
for y in range(24,50): px[25,y]=1
for x in range(13,28): px[x,23]=1
for x in range(cx-4,cx+3): px[x,58]=1
# ascii
for y in range(0,64):
    print(f"{y:>3} " + ''.join('#' if px[x,y]==0 else '.' for x in range(8,33)))
