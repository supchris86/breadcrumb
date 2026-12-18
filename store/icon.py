# Breadcrumb's menu icon: Crumb, the slice of bread, drawn big and shrunk to 25x25 in Pebble's 64 colours.
import sys
from PIL import Image, ImageDraw
S = 8
def crumb(size, out):
    W = size * S
    im = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    crust, inside, ink, cheek = (170, 85, 0, 255), (255, 170, 85, 255), (0, 0, 0, 255), (255, 85, 85, 255)
    u = W / 25.0
    def r(x0, y0, x1, y1): return [x0 * u, y0 * u, x1 * u, y1 * u]
    # crust: two bumps and the slice
    d.ellipse(r(1.5, 2, 13.5, 13), fill=crust); d.ellipse(r(11.5, 2, 23.5, 13), fill=crust)
    d.rounded_rectangle(r(1.5, 7, 23.5, 23.5), radius=4 * u, fill=crust)
    d.ellipse(r(3.5, 4, 12.5, 12), fill=inside); d.ellipse(r(12.5, 4, 21.5, 12), fill=inside)
    d.rounded_rectangle(r(3.5, 8, 21.5, 21.5), radius=3 * u, fill=inside)
    # face
    d.ellipse(r(7, 11, 10, 14), fill=ink); d.ellipse(r(15, 11, 18, 14), fill=ink)
    d.ellipse(r(4.6, 14.6, 7.4, 16.6), fill=cheek); d.ellipse(r(17.6, 14.6, 20.4, 16.6), fill=cheek)
    d.arc(r(9, 13, 16, 18.5), start=20, end=160, fill=ink, width=int(1.6 * u))
    small = im.resize((size, size), Image.LANCZOS)
    px = small.load()
    for y in range(size):
        for x in range(size):
            rr, g, b, a = px[x, y]
            if a < 110: px[x, y] = (0, 0, 0, 0); continue
            q = lambda v: min(255, int(round(v / 85.0)) * 85)
            px[x, y] = (q(rr), q(g), q(b), 255)
    small.save(out)
crumb(int(sys.argv[2]) if len(sys.argv) > 2 else 25, sys.argv[1])
