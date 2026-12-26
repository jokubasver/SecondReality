#!/usr/bin/env python3
"""LENS/ZOOM: picture (16 colours + 16 for the lens), 2x2 lens cell map and paths."""
import sys, os, struct, math
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import gfxconv, omf, quant

out = sys.argv[1]
def seg(n):
    _, d, _ = omf.segments(os.path.join(gfxconv.ROOT, 'LENS/_LENS%s.OBK' % n))
    return bytes(d[1])
def words(n):
    b = seg(n)
    return struct.unpack('<%dh' % (len(b) // 2), b)

PAD = 12                       # chunky padding rows above and below
exb = seg('EXB')
pal = [tuple(exb[16 + i * 3:19 + i * 3]) for i in range(256)]
pix = bytearray(exb[784:784 + 64000])
for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pentagram.txt')):
    v = [int(x) for x in line.split('#')[0].split()]
    if v:
        pix[v[0]:v[0] + len(v) - 1] = bytes(v[1:])
rows = [pix[y * 320:(y + 1) * 320] for y in range(200)]
idx, q = gfxconv.picture(rows, pal[:64], 320, 200, 16)
# the zoomer and the lens magnify the picture: no stray dots
rgb = np.array([[[c * 255 // 63 for c in pal[v & 63]] for v in r] for r in rows], float)
idx = quant.dither(rgb, q, 0.7, near=3).tolist()
# ... and as the zoomer skips pixels, a calmer version with the pentagram's
# faint lines a shade darker
Q = np.array(q, float)
zidx = quant.dither(rgb, q, 0.35, near=2)
lines = np.zeros((200, 320))
lum = (rgb * quant.W).sum(2)
skin = sorted((i for i in range(16) if q[i][0] > q[i][1] > q[i][2] and q[i][0] - q[i][2] < 110),
              key=lambda i: -sum(q[i]))
for y in range(46, 92):
    for x in range(138, 194):
        if ((x - 165.5) / 26) ** 2 + ((y - 68.5) / 21.5) ** 2 > 1: continue
        box = rgb[y - 6:y + 7, x - 6:x + 7].reshape(-1, 3)
        l = (box * quant.W).sum(1)
        if lum[y, x] < np.median(l) - 6:
            m = box[l >= np.median(l)].mean(0)
            n = min(range(len(skin)), key=lambda i: (((np.array(q[skin[i]]) - m) * quant.W) ** 2).sum())
            zidx[y, x] = skin[min(n + 1, len(skin) - 1)]
            lines[y, x] = 1
zidx = zidx.tolist()
# the darkest colour goes to index 0 (it is also the border colour)
d = min(range(16), key=lambda i: sum(q[i]))
perm = list(range(16))
perm[0], perm[d] = d, 0
q = [q[perm[i]] for i in range(16)]
idx = [[perm[v] for v in r] for r in idx]
zidx = [[perm[v] for v in r] for r in zidx]
skin = [perm[v] for v in skin]
H = gfxconv.Header('lens_data.h')
H.define('PAD', PAD)
H.array('pic', b''.join(gfxconv.planes(idx, 4, width=320)), chip=True)
# chunky picture, values c*4, PAD rows of colour 0 around it
ch = bytes(PAD * 320) + bytes(v * 4 for r in zidx for v in r) + bytes(PAD * 320)
H.array('chunky', ch)
ex0 = seg('EX0')

# The zoomer's texture: 256 x 256 pixels cut from the picture (the part makes
# it from the chunky picture), and for looking at it from further away its
# averages of 2 x 2, 4 x 4 ... 16 x 16 pixels
ZLEV = 5
PENTA = {1: 0.3, 2: 0.25}       # from how much of a pixel
trow = [min(max(y * 10 // 11 - 18, 0), 200) for y in range(256)]
trow = [0 if a > 199 else a for a in trow]
trgb = rgb[trow][:, 32:288]
mips = []
for l in range(1, ZLEV):
    n = 256 >> l
    a = trgb.reshape(n, 1 << l, n, 1 << l, 3).mean((1, 3))
    m = quant.dither(a, q, 0.35, near=2)
    # the average loses the pentagram: a shade darker where its lines are
    c = lines[trow][:, 32:288].reshape(n, 1 << l, n, 1 << l).mean((1, 3))
    for y, x in zip(*np.nonzero(c >= PENTA.get(l, 9))):
        k = min(range(len(skin)), key=lambda i: (((np.array(q[skin[i]]) - a[y, x]) * quant.W) ** 2).sum())
        m[y, x] = skin[min(k + 1, len(skin) - 1)]
    m = m.reshape(-1).tolist()
    mips += [m[i] << 4 | m[i + 1] for i in range(0, n * n, 2)]
H.array('zmips', mips)

# ---- lens: simulate the original row tables -> per pixel (source, group)
LW, LH = struct.unpack_from('<hh', ex0, 0)
M = {}
for n, kind, grp in ((1, 'row', 1), (2, 'pair', 2), (3, 'pair', 3), (4, 'rest', 0)):
    t = words('EX%d' % n)
    for y in range(LH):
        p, c = t[y * 2] // 2, t[y * 2 + 1]
        if not c or (n == 1 and c < 4):
            continue
        s = t[p]
        q0 = p + 1
        for k in range(c):
            if kind == 'row':
                d, sr = s + k, s + t[q0 + k]
            elif kind == 'pair':
                d, sr = s + t[q0 + 2 * k], s + t[q0 + 2 * k + 1]
            else:
                d = sr = s + t[q0 + k]
            M[(y, d)] = (sr + y * 320, grp)
CW, CH = 80, (LH + 1) // 2     # cells per row (padded to 10 words), cell rows
center = (LH // 2) * 320 + LW // 2
cells, group = [], []         # source offset, zone (1 glass, 2 rim, 3 highlight)
for cy in range(CH):
    for cx in range(CW):
        src = None
        z = [v[1] for v in (M.get((cy * 2 + yy, cx * 2 + xx)) for yy in (0, 1) for xx in (0, 1)) if v and v[1]]
        group.append(max(sorted(set(z)), key=z.count) if z else 1)
        for (yy, xx) in ((0, 0), (0, 1), (1, 0), (1, 1)):
            v = M.get((cy * 2 + yy, cx * 2 + xx))
            if v and v[1]:
                src = v[0]
                break
        if src is None:
            src = cy * 2 * 320 + cx * 2
        cells.append(src - center)
# 16 colours for the lens: the picture's 16 with the tint of each zone,
# weighted by the zone sizes
hist = np.bincount(np.array(idx).reshape(-1), minlength=16) + 200
base6 = [[v >> 2 for v in c] for c in q]
want, base, wgt = [], [], []
for z in (1, 2, 3):
    n = sum(1 for (y, x), v in M.items() if v[1] == z)
    for i in range(16):
        want.append([min(63, base6[i][k] + ex0[4 + (z - 1) * 3 + k]) for k in range(3)])
        base.append(base6[i])
        wgt.append(int(max(1, 60 * hist[i] / 64000 * n / 1000 * (3 if z > 1 else 1))))
im = np.array([[v * 255 / 63 for v in c] for c, n in zip(want, wgt) for _ in range(n)])
lpal = quant.choose_palette(im[None], 16, power=0.7)
d = ((np.array(want)[:, None] * 255 / 63 - lpal[None]) * quant.W) ** 2
lmap = d.sum(2).argmin(1)
# (the tint comes in first and the picture's part fades in: base part)
lbase = [[int(round(np.average([base[j][k] for j in range(48) if lmap[j] == i] or [0]))) for k in range(3)] for i in range(16)]
H.array('pal', gfxconv.pal6(q) + [min(63, int(v) >> 2) for c in lpal for v in c] + [v for c in lbase for v in c])
H.array('lensmap', [int(v) for v in lmap])
# unrolled gather + C2P code, one subroutine per cell row (68000 opcodes):
#   move.b d16(a0),d1 ; move.l/or.l d8(a2,d1.w),d0 (x4) ; movep.l d0,d16(a3)
# (a4, a6 instead of a2: the tables of zones 2 and 3)
# only the 8 cell groups that touch the lens are generated
def masked(y, x):
    return 0 <= y < LH and (M.get((y, x)) or (0, 0))[1] != 0
code, rowoff = [], []
for cy in range(CH):
    rowoff.append(len(code) * 2)
    for g in range(10):
        if not any(masked(cy * 2 + yy, x) for yy in (0, 1) for x in range(g * 16, g * 16 + 16)):
            continue
        for half in (0, 1):
            for j in range(4):
                c = cells[cy * CW + g * 8 + half * 4 + j]
                code += [0x1228, c & 0xffff]
                an = 2 * group[cy * CW + g * 8 + half * 4 + j]
                code += [(0x2030 if j == 0 else 0x80b0) | an, 0x1000 | ((-128 + 64 * j) & 0xff)]
            code += [0x01cb, g * 8 + half]
    code.append(0x4e75)
H.array('lcode', code, 'u16')
H.array('lrows', rowoff, 'u16')
# 1x1 lens mask: 11 words per row (last one empty)
mask = []
for y in range(LH):
    bits = [1 if (M.get((y, x)) or (0, 0))[1] else 0 for x in range(176)]
    for w in range(11):
        v = 0
        for i in range(16):
            v = v * 2 + bits[w * 16 + i]
        mask.append(v)
H.array('lmask', mask, 'u16', chip=True)
H.define('LENSW', LW)
H.define('LENSH', LH)
H.define('CROWS', CH)

exp = seg('EXP')
a = struct.unpack_from('<h', exp, 2)[0]
p1 = struct.unpack_from('<%dh' % a, exp, 4)
p2n = (len(exp) - 4 - 2 * a) // 2
p2 = struct.unpack_from('<%dh' % p2n, exp, 4 + 2 * a)
H.array('path1', p1, 's16')
H.array('path2', p2, 's16')
H.define('PATH1N', a // 2)
H.define('PATH2N', p2n // 4)
# rows of the texture seen from close (texels closer than 1.55 per cell; see
# zoom_view), without wrapping around

rows_seen = []
for i in range(p2n // 4):
    x, y, xa, ya = p2[i * 4:i * 4 + 4]
    if math.hypot(xa, ya) < 1.55 * 512:
        for r in (0, 100):              # (rows of the original)
            for c in (0, 162):
                rows_seen.append(y + ((r + 1.75) * 307 / 256 * ya - c * xa) / 1024)
H.define('ZTOPROW', math.floor(min(rows_seen)) - 2)
H.define('ZTEXROWS', math.ceil(max(rows_seen)) + 3 - math.floor(min(rows_seen)) + 2)
H.write(out)
