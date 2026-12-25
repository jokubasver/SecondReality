#!/usr/bin/env python3
"""U2A (first vector part, ships over the horizon) data: the flight as
outlines (tools/vecanim.py), its end, when the ships are small, as pictures,
and the background with colours that change from line to line."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
from collections import Counter
import numpy as np
from PIL import Image, ImageDraw
import gfxconv, horizon, planarmap, vecanim, visu, visu2c

out = sys.argv[1]
SMALL = 216                     # first field with a picture
visu2c.convert('U2A', 'u2a', out)
vecanim.build('U2A', 'u2a', out, 0, 7, 5, 2, 3, 2, budget=36000, last=SMALL // 2 + 1,
              area=1, thin=0.25, near=6, vivid=6)

H = gfxconv.Header('u2a_bg.h')

# ---- the small ships, one picture per field, 7 colours
fr = planarmap.load(os.path.join(out, 'u2a_polys.bin'))[SMALL:]
rgb = [tuple(min(255, v * 4) for v in c)
       for c in visu.Scene(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../../MAIN/DATA/U2A')).palette]


def draw(polys):
    im = Image.new('P', (320, 150), 0)
    d = ImageDraw.Draw(im)
    for c, p, ids in polys:
        d.polygon([tuple(q) for q in p], fill=c & 255)
    return np.asarray(im)


pics = [draw(q) for t, q in fr]


def palette(pics, n=7):
    """n 12 bit colours for the shades in the pictures"""
    w = Counter()
    for a in pics:
        s = max(1, (a > 0).sum()) ** 0.5
        for c, k in Counter(a[a > 0].tolist()).items():
            w[c] += k / s
    cl = [(v, np.array(rgb[c], float)) for c, v in w.items()]
    while len(cl) > n:
        i, j = min(((i, j) for i in range(len(cl)) for j in range(i)), key=lambda q: (
            cl[q[0]][0] * cl[q[1]][0] / (cl[q[0]][0] + cl[q[1]][0]) * ((cl[q[0]][1] - cl[q[1]][1]) ** 2).sum()))
        a, b = cl[i], cl[j]
        cl = [c for k, c in enumerate(cl) if k not in (i, j)]
        cl.append((a[0] + b[0], (a[0] * a[1] + b[0] * b[1]) / (a[0] + b[0])))
    pal = sorted(set(vecanim.amiga(m) for v, m in cl))
    of = {c: 1 + min(range(len(pal)), key=lambda i: vecanim.off(rgb[c], pal[i])) for c in w}
    return pal, of


PARTS = 4                       # palettes for the flight's end
rect, data, pals = [], bytearray(), []
n = len(pics)
cut = [n * i // PARTS for i in range(PARTS + 1)]
for a, b in zip(cut, cut[1:]):
    pal, of = palette(pics[a:b])
    pals += [0] + [r << 8 | g << 4 | b_ for r, g, b_ in pal] + [0] * (7 - len(pal))
    lut = np.zeros(256, np.uint8)
    for c, s in of.items():
        lut[c] = s
    for p in pics[a:b]:
        q = lut[p]
        ys, xs = np.nonzero(q)
        x0, x1, y0, y1 = xs.min() // 16, xs.max() // 16 + 1, ys.min(), ys.max() + 1
        rect += [x0, x1 - x0, y0, y1 - y0]
        for y in range(y0, y1):
            for k in range(3):
                data += np.packbits(q[y, x0 * 16:x1 * 16] >> k & 1).tobytes()
H.array('small_rect', bytes(int(v) for v in rect))
H.array('small_data', bytes(data))
H.array('small_pal', pals, 'u16')
H.define('SMALL_FIRST', SMALL)
H.define('SMALL_N', n)
H.define('SMALL_PARTS', PARTS)

# ---- background: the right half of the ALKU horizon.  It has 16 colours;
# per line black and 7 others, set by the copper.
idx, qpal, _ = horizon.alku_horizon()
rows = np.array([r[320:640] for r in idx])
col = [tuple(v >> 4 for v in c[:3]) for c in qpal]
d = np.array([[vecanim.off([v * 17 for v in a], b) for b in col] for a in col])
black = col.index((0, 0, 0))
slot = [None] * 8               # colour in each slot
last = [0] * 8
pix = np.zeros(rows.shape, np.uint8)
cop, lines = [], []
use = []
for r in rows:
    use.append([c for c, _ in Counter(r.tolist()).most_common() if c != black][:7])
for y, r in enumerate(rows):
    want = use[y]
    for c in want:
        if c in slot:
            continue
        # the slot whose colour is needed again last
        def again(s):
            for k in range(y + 1, len(use)):
                if slot[s] in use[k]:
                    return k
            return 1000
        s = max((s for s in range(1, 8) if slot[s] not in want), key=lambda s: (slot[s] is None, again(s)))
        slot[s] = c
        rr, g, b = col[c]
        cop += [y, s, rr << 8 | g << 4 | b]
    have = [black] + slot[1:]
    for c in set(r.tolist()):
        s = min((s for s in range(8) if have[s] is not None), key=lambda s: d[c][have[s]])
        pix[y][r == c] = s
H.array('bg_planes', b''.join(np.packbits(pix[y] >> k & 1).tobytes() for y in range(150) for k in range(3)))
H.array('bg_change', cop, 'u16')
H.define('BG_CHANGES', len(cop) // 3)
H.write(out)
print('U2A: %d colour changes, %d small pictures, %d bytes' % (len(cop) // 3, n, len(data)))
