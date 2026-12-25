#!/usr/bin/env python3
"""RAYSCRL (WATER): background (16 colours), the sword strip (16 colours), refraction map."""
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

# the maps: for each scroll buffer pixel the screen pixels it shows at.  All
# three are drawn at the same scroll position, so they are one map here: the
# screen bytes and the bits in them
SCR = 158
grp = [[{} for x in range(SCR)] for y in range(34)]
for t in (1, 2, 3):
    b = seg('WAT%d' % t)
    w = struct.unpack('<%dH' % (len(b) // 2), b)
    i = 0
    for k in range(SCR * 34):
        g = grp[k // SCR][k % SCR]
        for p in w[i + 1:i + 1 + w[i]]:
            off = (p // 320) * 40 + (p % 320) // 8
            g[off] = g.get(off, 0) | 0x80 >> (p % 8)
        i += 1 + w[i]
nb = np.array([[len(g) for g in r] for r in grp])
used = nb > 0

# Number the 32 colours so that a step of the sword (a pixel) flips few
# bitplanes: a flip of a plane costs 32 cycles + 16 per byte, or 20 if it is
# more than a bit there (see draw.S).  From sword to sword the bits that
# differ are flipped, from or to the background those of the sword's colour
# and those of the background's.
flip = np.array([[32 + sum(20 if m & (m - 1) else 16 for m in g.values()) for g in r] for r in grp])
bgi = np.array(idx).reshape(-1, 8)[:, ::-1]     # per byte, bit 0 first
bgn = np.array([[np.bincount([bgi[off, b] for off, m in g.items() for b in range(8) if m >> b & 1],
                             minlength=16) for g in r] for r in grp])
pop = np.array([bin(i).count('1') for i in range(32)])
def number(st, num):
    SS, S, BB, BE = np.zeros((32, 32)), np.zeros(32), np.zeros(32), np.zeros((34, SCR))
    for p in range(1, FW - SCR + 1):
        now, old = st[:, p:p + SCR], st[:, p - 1:p - 1 + SCR]
        ch = (now != old) & used
        edge = ch & ((now == 0) | (old == 0))
        w = flip * (2 if 250 <= p <= 400 else 1)        # (the most work is there)
        np.add.at(SS, (now[ch & ~edge], old[ch & ~edge]), w[ch & ~edge])
        np.add.at(S, (now + old)[edge], w[edge])
        BE += edge * (2 if 250 <= p <= 400 else 1)
    BB[:16] = (BE[:, :, None] * bgn).sum((0, 1)) * 15
    cost = lambda n: (SS * pop[n[:, None] ^ n[None, :]]).sum() + ((S + BB) * pop[n]).sum()
    best = cost(num)
    while True:
        start = best
        for a in range(1, 32):          # (0 stays the border)
            for b in range(a + 1, 32):
                n = num.copy()
                n[a], n[b] = num[b], num[a]
                c = cost(n)
                if c < best: best, num = c, n
        if best == start: return num
# And give up a little of the sword's colours for it: in each row the colours
# with the smallest sum of (weighted) squared errors and SMOOTH * cycles
SMOOTH = 4
strip = np.array(strip).reshape(34, FW)
true = np.array([[pal[v] for v in font[r * 400:r * 400 + SW]] for r in range(34)], float) * 255 / 63
err = np.zeros((34, FW, 16))
err[:, 158:158 + SW] = (((true[:, :, None] - (np.array(swpal) * 4 + 2)) * (.6, .8, .35)) ** 2).sum(-1)
def smooth(num):
    out = strip.copy()
    n = num[16:]
    for y in range(34):
        w = SMOOTH * flip[y][used[y]].mean()
        turn, end = w * pop[n[:, None] ^ n[None, :]], w * pop[n]
        x = 0
        while x < FW:
            z = x
            while strip[y, z]: z += 1
            if z > x:
                c, back = err[y, x] + end, []
                for i in range(x + 1, z):
                    t = c[:, None] + turn
                    back.append(t.argmin(0))
                    c = t.min(0) + err[y, i]
                k = [int((c + end).argmin())]
                for bk in back[::-1]: k.append(int(bk[k[-1]]))
                out[y, x:z] = 16 + np.array(k[::-1])
            x = z + 1
    return out
num, st = np.arange(32), strip
for i in range(3):
    num = number(st, num)
    st = smooth(num)
num = number(st, num)
order = np.argsort(num)
colours = [tuple(v >> 2 for v in q[i]) if i < 16 else swpal[i - 16] for i in order]
idx = [[int(num[v]) for v in r] for r in idx]
st = np.where(st > 0, num[st], 0)
H = gfxconv.Header('water_data.h')
bgp = b''.join(gfxconv.planes(idx, 5, width=320))
H.raw('static u8 bg[%d] CHIPDATA __attribute__((aligned(8))) = {%s};\n' % (len(bgp), ','.join(map(str, bgp))))
H.array('wpal', [v for c in colours for v in c])
H.define('STEPS', FW - SCR)
H.define('SCR', SCR)
# where the colour changes in each row of the strip: column, and what
# changes: the bits that differ, or 32 + the sword's colour if the other is
# the background
H.array('wedge', [v for r in st for x in range(1, FW) if r[x] != r[x - 1]
                  for v in (x, r[x] ^ r[x - 1] if r[x] and r[x - 1] else 32 + r[x] + r[x - 1])], 'u16')
H.array('wedges', [int((r[1:] != r[:-1]).sum()) for r in st], 'u16')
# the first and last column that shows anywhere, for each row
H.array('wcols', [int(np.flatnonzero(r)[i]) for r in nb for i in (0, -1)], 'u8')
# the map: number of words for each pixel, then their offsets and bits
words = []
for r in grp:
    for g in r:
        w = {}
        for off, m in g.items(): w[off & ~1] = w.get(off & ~1, 0) | (m if off & 1 else m << 8)
        words.append(sorted(w.items()))
H.array('wcount', [len(w) for w in words], 'u8')
H.array('woff', [o for w in words for o, _ in w], 'u16')
H.array('wmask', [m for w in words for _, m in w], 'u16')
# the size of the code made from it (4 bytes for a flip of one bit, else 6;
# 2 at the end of a pixel's)
size = [0] * 34
for i, w in enumerate(words):
    size[i // SCR] += 4
    for off, m in w:
        for f in [m] + [m & (bgp[k * 8000 + off] << 8 | bgp[k * 8000 + off + 1]) for k in range(5)]:
            if f: size[i // SCR] += 6 if f & (f - 1) else 4
assert max(size) < 32768
H.define('WCODE', sum(size))
print('water: %d KB of code' % (sum(size) >> 10))
H.write(out)
