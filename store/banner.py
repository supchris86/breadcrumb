# Breadcrumb's 720x320 store banner: Crumb on a notebook page, a trail of crumbs to a little flag, the title in
# sketchy ink, and a watch showing a turn. Drawn at 3x and shrunk for smooth edges.
import math, random
from PIL import Image, ImageDraw, ImageFont, ImageFilter
K = 3
W, H = 720 * K, 320 * K
rnd = random.Random(7)
img = Image.new('RGB', (W, H), (255, 248, 222))
d = ImageDraw.Draw(img)
INK = (43, 29, 14); ORANGE = (244, 128, 32); CRUST = (154, 90, 30); CRUMB = (255, 196, 110); BERRY = (230, 60, 80)
def P(x, y): return (x * K, y * K)
def wob(pts, j=1.6, n=4):
    out = []
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        for k in range(n):
            t = k / n
            out.append(((x0 + (x1 - x0) * t + rnd.uniform(-j, j)) * K, (y0 + (y1 - y0) * t + rnd.uniform(-j, j)) * K))
    out.append((pts[-1][0] * K, pts[-1][1] * K))
    return out
def line(pts, w, color, j=1.2):
    q = wob(pts, j)
    d.line(q, fill=color, width=int(w * K), joint='curve')
    r = w * K / 2
    for x, y in (q[0], q[-1]): d.ellipse([x - r, y - r, x + r, y + r], fill=color)
def blob(cx, cy, rx, ry, fill, outline=None, ow=3, j=1.2, n=28):
    pts = [((cx + rx * math.cos(a) + rnd.uniform(-j, j)) * K, (cy + ry * math.sin(a) + rnd.uniform(-j, j)) * K)
           for a in [2 * math.pi * i / n for i in range(n)]]
    d.polygon(pts, fill=fill)
    if outline: d.line(pts + [pts[0]], fill=outline, width=int(ow * K), joint='curve')

# Notebook page: ruled lines and a margin line
for y in range(34, 320, 30):
    d.line([P(0, y), P(720, y)], fill=(240, 226, 186), width=K * 2)
d.line([P(24, 0), P(24, 320)], fill=(246, 190, 180), width=K * 2)
# Doodles: little stars and squiggles
for (x, y) in [(300, 30), (512, 24), (690, 300), (226, 296), (470, 300)]:
    for a in range(4):
        ang = a * math.pi / 4
        line([(x - 7 * math.cos(ang), y - 7 * math.sin(ang)), (x + 7 * math.cos(ang), y + 7 * math.sin(ang))], 2, (230, 190, 120), 0.5)

# The trail: crumbs winding from Crumb's feet across the page to a flag on a hill
trail = []
for i in range(40):
    t = i / 39
    x = 150 + t * 300
    y = 286 - 14 * math.sin(t * math.pi * 2.2) - t * 4
    trail.append((x, y))
# hill + flag
blob(478, 296, 46, 20, (150, 200, 90), INK, 3)
line([(478, 278), (478, 222)], 4, INK, 0.6)
d.polygon([P(480, 222), P(514, 234), P(480, 248)], fill=INK)
d.polygon([P(482, 226), P(509, 234), P(482, 244)], fill=BERRY)
for i, (x, y) in enumerate(trail[::3]):
    r = 4.5 + (i % 3) * 1.2
    blob(x + 1.5, y + 1.5, r + 1.5, r + 1.2, CRUST, None)
    blob(x, y, r, r * 0.85, CRUMB, None)

# Crumb, walking and waving
cx, cy, s = 118, 182, 150
hw = s / 2; top = cy - s * 0.42; bottom = cy + s * 0.5; r = s / 4 + 2
# legs mid-stride
line([(cx - 26, bottom - 4), (cx - 40, bottom + 26)], 7, INK, 0.5)
line([(cx + 26, bottom - 4), (cx + 30, bottom + 28)], 7, INK, 0.5)
blob(cx - 44, bottom + 29, 12, 6, INK); blob(cx + 36, bottom + 31, 12, 6, INK)
# arms: one waving, one holding a crumb bag
line([(cx - hw + 4, cy + 10), (cx - hw - 34, cy - 40)], 7, INK, 0.8)
blob(cx - hw - 38, cy - 46, 9, 9, INK)
line([(cx + hw - 4, cy + 14), (cx + hw + 26, cy + 44)], 7, INK, 0.8)
blob(cx + hw + 34, cy + 52, 15, 13, (220, 160, 90), INK, 3)   # a little sack of crumbs
line([(cx + hw + 26, cy + 40), (cx + hw + 42, cy + 40)], 3, INK, 0.3)
# crust and inside
blob(cx - hw + r, top, r + 6, r + 6, CRUST); blob(cx + hw - r, top, r + 6, r + 6, CRUST)
d.rounded_rectangle([P(cx - hw - 6, top), P(cx + hw + 6, bottom + 6)], radius=26 * K, fill=CRUST)
d.rectangle([P(cx - hw + r, top - r - 6), P(cx + hw - r, top + 10)], fill=CRUST)
blob(cx - hw + r, top + 1, r - 2, r - 2, CRUMB, None, j=0.5); blob(cx + hw - r, top + 1, r - 2, r - 2, CRUMB, None, j=0.5)
d.rounded_rectangle([P(cx - hw + 3, top), P(cx + hw - 3, bottom - 3)], radius=20 * K, fill=CRUMB)
d.rectangle([P(cx - hw + r, top - r + 3), P(cx + hw - r, top + 6)], fill=CRUMB)
# air holes
for (x, y, rr) in [(cx - 40, bottom - 22, 3), (cx + 44, top + 6, 2.5), (cx + 30, bottom - 14, 2), (cx - 30, top + 2, 2)]:
    blob(x, y, rr, rr, (232, 160, 70))
# face
blob(cx - 26, cy - 8, 8, 9, INK); blob(cx + 26, cy - 8, 8, 9, INK)
blob(cx - 23, cy - 11, 3, 3, (255, 255, 255)); blob(cx + 29, cy - 11, 3, 3, (255, 255, 255))
blob(cx - 46, cy + 14, 10, 6, (245, 140, 130)); blob(cx + 46, cy + 14, 10, 6, (245, 140, 130))
d.chord([P(cx - 22, cy + 2), P(cx + 22, cy + 34)], 0, 180, fill=INK)
d.chord([P(cx - 12, cy + 14), P(cx + 12, cy + 32)], 20, 160, fill=BERRY)

# Title: ink first, orange a little off the lines
title = ImageFont.truetype('/usr/share/fonts/truetype/google-fonts/ofl/archivoblack/ArchivoBlack-Regular.ttf', 43 * K)
tag = ImageFont.truetype('/usr/share/fonts/truetype/google-fonts/ofl/comicrelief/ComicRelief-Bold.ttf', 18 * K)
tx, ty = 212, 64
for dx in range(-3, 4):
    for dy in range(-3, 4):
        if dx * dx + dy * dy <= 10: d.text(P(tx + dx, ty + dy), 'Breadcrumb', font=title, fill=INK)
d.text(P(tx - 2, ty - 2), 'Breadcrumb', font=title, fill=ORANGE)
# a scribbled underline
line([(tx + 4, ty + 62), (tx + 110, ty + 58), (tx + 210, ty + 64), (tx + 300, ty + 59)], 4, INK, 1.4)
d.text(P(tx + 4, ty + 74), 'hand-drawn turn-by-turn', font=tag, fill=INK)
d.text(P(tx + 4, ty + 98), 'right on your wrist', font=tag, fill=(122, 101, 72))

# A watch (a generic one) showing a turn
wx, wy, sw, sh = 550, 70, 144, 168
d.rounded_rectangle([P(wx + 18, 0), P(wx + sw - 18, wy + 10)], radius=10 * K, fill=(70, 60, 55))
d.rounded_rectangle([P(wx + 18, wy + sh + 10), P(wx + sw - 18, 320)], radius=10 * K, fill=(70, 60, 55))
d.rounded_rectangle([P(wx - 14, wy - 16), P(wx + sw + 14, wy + sh + 16)], radius=26 * K, fill=INK)
d.rounded_rectangle([P(wx - 10, wy - 12), P(wx + sw + 10, wy + sh + 12)], radius=22 * K, fill=(190, 192, 196))
for by in (wy + 40, wy + 84, wy + 128):
    d.rounded_rectangle([P(wx + sw + 10, by), P(wx + sw + 18, by + 20)], radius=3 * K, fill=INK)
d.rounded_rectangle([P(wx - 22, wy + 84), P(wx - 10, wy + 104)], radius=3 * K, fill=INK)
screen = Image.open('/tmp/bcs/basalt/01.png').convert('RGB').resize((sw * K, sh * K), Image.NEAREST)
d.rectangle([P(wx - 3, wy - 3), P(wx + sw + 3, wy + sh + 3)], fill=INK)
img.paste(screen, P(wx, wy))
# a little speech bubble from Crumb
blob(260, 236, 62, 24, (255, 255, 255), INK, 3)
d.polygon([P(214, 250), P(196, 270), P(226, 256)], fill=INK)
d.polygon([P(217, 250), P(203, 264), P(224, 254)], fill=(255, 255, 255))
d.text(P(214, 222), 'this way!', font=ImageFont.truetype('/usr/share/fonts/truetype/google-fonts/ofl/comicrelief/ComicRelief-Bold.ttf', 20 * K), fill=INK)

img = img.resize((720, 320), Image.LANCZOS)
img.save('/tmp/breadcrumb-banner.png')
