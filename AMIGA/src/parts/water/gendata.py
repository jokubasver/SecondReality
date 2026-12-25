#!/usr/bin/env python3
"""RAYSCRL (WATER): background (16 colours), the sword strip (16 colours), refraction maps."""
import sys, os, struct
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import gfxconv, omf

out = sys.argv[1]
def seg(n):
    _, d, _ = omf.segments(os.path.join(gfxconv.ROOT, 'WATER/%s.OBJ' % n))
    return bytes(d[1])
bkg = seg('BKG')
mk = seg('MIEKKA')
pal = [tuple(mk[10 + i * 3:13 + i * 3]) for i in range(256)]
pix = bkg[778:778 + 64000]
rows = [pix[y * 320:(y + 1) * 320] for y in range(200)]
idx, q = gfxconv.picture(rows, pal, 320, 200, 16)
# darkest colour first (border)
d = min(range(16), key=lambda i: sum(q[i]))
perm = list(range(16))
perm[0], perm[d] = d, 0
q = [q[perm[i]] for i in range(16)]
idx = [[perm[v] for v in r] for r in idx]
# the sword strip in its own 16 colours (palette entries 16-31): per pixel
# 0 (none) or 16 + colour; 158 empty columns in front and behind (the
# original keeps scrolling empty columns once the image has passed)
font = mk[778:778 + 400 * 34]
SW = 390
FW = 158 + SW + 160
used = sorted(set(v for v in font if v))
import numpy as np, quant
swrgb = np.array([[c * 255 / 63 for c in pal[v]] for v in font if v], float)[None]
swp = quant.choose_palette(swrgb, 16)
qmap = {v: int(quant.dither(np.array([[[c * 255 / 63 for c in pal[v]]]], float), swp)[0, 0]) for v in used}
swpal = [tuple(int(c) >> 2 for c in p) for p in swp]
strip = []
for r in range(34):
    strip += [0] * 158 + [16 + qmap[font[r * 400 + x]] if font[r * 400 + x] else 0 for x in range(SW)] + [0] * 160

# number the colours so that those that replace each other often differ in
# few bitplanes: how often, for a scroll step of 7 pixels
maps = []
for t in (1, 2, 3):
    b = seg('WAT%d' % t)
    w = struct.unpack('<%dH' % (len(b) // 2), b)
    i = 0
    m = []
    for k in range(158 * 34):
        m.append(w[i + 1:i + 1 + w[i]])
        i += 1 + w[i]
    maps.append(m)
flat = np.array([v for r in idx for v in r])
st = np.array(strip)
src = np.array([(k // 158) * FW + k % 158 for m in maps for k in range(158 * 34) for _ in m[k]])
back = flat[np.array([p for m in maps for ps in m for p in ps])]
cnt = np.zeros((32, 32))
for p in range(7, FW - 158, 5):
    now, old = st[src + p], st[src + p - 7]
    np.add.at(cnt, (np.where(now > 0, now, back), np.where(old > 0, old, back)), 1)
bits = np.array([[bin(a ^ b).count('1') for b in range(32)] for a in range(32)])
num = np.arange(32)
cost = lambda n: (cnt * bits[n][:, n]).sum()
best = first = cost(num)
while True:
    start = best
    for a in range(1, 32):          # (0 stays the border)
        for b in range(a + 1, 16 if a < 16 else 32):
            n = num.copy()
            n[a], n[b] = num[b], num[a]
            if cost(n) < best:
                best, num = cost(n), n
    if best == start: break
print('water: bitplane changes %.0f%%' % (100 * best / first))
order = np.argsort(num)
q = [q[i] for i in order[:16]]
swpal = [swpal[i - 16] for i in order[16:]]
idx = [[int(num[v]) for v in r] for r in idx]
strip = [int(num[v]) if v else 0 for v in strip]
H = gfxconv.Header('water_data.h')
H.array('bg', b''.join(gfxconv.planes(idx, 4, width=320)))
H.array('bgpal', gfxconv.pal6(q))
H.array('swmask', strip)
H.define('FW', FW)
open(os.path.join(out, 'water_fw.i'), 'w').write('FW = %d\n' % FW)
H.array('swpal', [c for col in swpal for c in col])
bgidx = idx
# first and last column of the sword in each row of the strip
ext = [[x for x in range(FW) if strip[r * FW + x]] for r in range(34)]
H.array('swext', [v for e in ext for v in (e[0], e[-1])], 's16')
# maps: only the scroll buffer pixels that show somewhere: column, bytes
# that follow, then pairs (byte offset, bit | background * 2 << 8).  Index:
# for every 8th column of each row (and the row's end) the word offset in
# the map and the number of pixels before
for t, m in enumerate(maps, 1):
    n = 0
    o = []
    ix = []
    for k in range(158 * 34):
        x = k % 158
        if x % 8 == 0:
            ix += [len(o), n]
        if m[k]:
            o += [x, len(m[k]) * 4]
            n += 1
            for p in m[k]:
                o += [(p // 320) * 40 + (p % 320) // 8, (7 - (p % 8)) | (bgidx[p // 320][p % 320] << 9)]
        if x == 157:
            ix += [len(o), n]
    H.array('wmap%d' % t, o, 'u16')
    H.array('wix%d' % t, ix, 'u16')
H.write(out)
