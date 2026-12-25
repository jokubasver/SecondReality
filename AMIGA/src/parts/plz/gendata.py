#!/usr/bin/env python3
"""PLZPART: plasma sine tables (pre-arranged for the copper plasma) and
the plasma palettes; cube textures and palettes."""
import sys, os, math
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import gfxconv

out = sys.argv[1]
SRC = os.path.join(gfxconv.ROOT, 'PLZPART')

def inc(name, kw):
    v = []
    for line in open(os.path.join(SRC, name), encoding='latin1'):
        line = line.strip()
        if line.lower().startswith(kw):
            v += [int(x) for x in line[2:].split(',') if x.strip()]
    return v

# The original tables (PSINI.INC etc.) add 15th..21st harmonics that show
# as fine texture at 4 pixel steps; at the Amiga's coarser sampling they
# alias into noise, so the tables are rebuilt without them.
D = math.pi * 2 / 4096
l4 = [int((math.sin(a * D) * 55 + math.sin(a * D * 5) * 8 + 64) * 8) for a in range(8192)]
l16 = [int((math.sin(a * D) * 55 + math.sin(a * D * 4) * 5 + 64) * 16) for a in range(8192)]
ptau = [int(x) for x in open(os.path.join(SRC, 'PTAU.PRE')).read().replace('{', '').replace('}', '').replace(';', '').split(',') if x.strip()]
ptau += [0] * (256 - len(ptau))

H = gfxconv.Header('plz_data.h')
# value = P[c1 + 80x + L16[R - 8x]] + P[S2 - 8x + L4[Q + 96x]]
#   R = c2 + y + 320, S2 = c3 + 2y + 320, Q = c4 + y
# With the index of the first rearranged it is, for b = R - 8x,
#   P[(c1 + 10R) + L16[b] - 10b]
# so a row of the screen is a row of the texture T1[a][b] = P[a + L16[b] - 10b]
# with a in steps of 16 and b in steps of 8: 40 bytes next to each other.
# Likewise, for b = Q + 96x,
#   P[(S2 + Q/12) + L4[b] - b/12]
# is a row of T2[a][b], b in steps of 24, sorted so that every fourth is next
# to each other.
HALF, ROWSTEP = 35, 8           # rows per picture and y from one to the next
# T1's rows are 5 * 16 apart, as far as a screen row's are: so the next one is
# always STRIDE1 on, and one byte back
XROWS1 = 16 * ((256 + HALF + 15) // 16)
STRIDE1 = HALF + 512 + 40
off1 = []
for i in range(STRIDE1):
    b = (-(i - HALF) * 8 + 4) & 4095
    off1.append((l16[b] - 10 * b + 8) & 4095)
STRIDE2 = 4 * 84
XROWS2 = 16 * ((256 + 24 + HALF + 15) // 16)
off2 = []
for i in range(STRIDE2):
    b = 24 * (i // 84) + 12 + 96 * (i % 84)
    off2.append((l4[b & 4095] - b // 12 + 8) & 4095)
at2 = []                        # by Q / 8: where a row starts
for q in range(512 + HALF):
    Q = (q * 8 + 4) & 4095
    c, p = Q // 96, Q % 96 // 24
    at2.append(p * 84 + c + STRIDE2 * ((2 * p + 1 + 8 * c) >> 4))
for n in ('HALF', 'STRIDE1', 'STRIDE2', 'XROWS1', 'XROWS2'):
    H.define(n, globals()[n])
open(os.path.join(out, 'plz_sizes.i'), 'w').write('HALF = %d\nSTRIDE1 = %d\nSTRIDE2 = %d\n' % (HALF, STRIDE1, STRIDE2))
# even, so that the sum of two is the byte offset of a word
H.array('wave', [2 * round((math.sin(a * D) * 55 + math.sin(a * D * 6) * 5 + 64) / 2) for a in range(8192)])
H.array('off1', off1, 'u16')
H.array('off2', off2, 'u16')
H.array('at2', at2, 's16')

# palettes (PLZ.C init_plz), 6 bit; entry 0 stays black
pals = [[0] * 768 for _ in range(5)]
def fill(n, ents):
    p = pals[n]
    for i, c in enumerate(ents):
        p[3 + i * 3:6 + i * 3] = list(c)
T = ptau
fill(0, [(T[a], T[0], T[0]) for a in range(1, 64)] + [(T[63 - a], T[0], T[0]) for a in range(64)] +
     [(T[0], T[0], T[a]) for a in range(64)] + [(T[a], T[0], T[63 - a]) for a in range(64)])
fill(1, [(T[a], T[0], T[0]) for a in range(1, 64)] + [(T[63 - a], T[0], T[a]) for a in range(64)] +
     [(T[0], T[a], T[63 - a]) for a in range(64)] + [(T[a], T[63], T[a]) for a in range(64)])
fill(3, [(T[a], T[0], T[0]) for a in range(1, 64)] + [(T[63], T[a], T[a]) for a in range(64)] +
     [(T[63 - a], T[63 - a], T[63]) for a in range(64)] + [(T[0], T[0], T[63]) for a in range(64)])
fill(2, [(T[0] // 2,) * 3 for a in range(1, 64)] + [(T[a] // 2,) * 3 for a in range(64)] +
     [(T[63 - a] // 2,) * 3 for a in range(64)] + [(T[0] // 2,) * 3 for a in range(64)])
fill(4, [(T[63 - a * 64 // 75],) * 3 for a in range(1, 75)] + [(0, 0, 0)] * 106 +
     [(T[a * 64 // 75] * 8 // 10, T[a * 64 // 75] * 9 // 10, T[a * 64 // 75]) for a in range(75)])
H.array('plzpal', [v for p in pals for v in p[:768]])
H.write(out)

# ---------------------------------------------------------------- the cube
def dbwords(name):
    b = []
    for line in open(os.path.join(SRC, name), encoding='latin1'):
        line = line.strip()
        if line.lower().startswith('db'):
            b += [int(x) for x in line[2:].split(',') if x.strip()]
    return [((b[i] | b[i + 1] << 8) ^ 0x8000) - 0x8000 for i in range(0, len(b) - 1, 2)]

sinit = dbwords('SINIT.INC')
H2 = gfxconv.Header('cube_data.h')
H2.array('sinit', sinit[:1280], 's16')
coef = inc('SPLINE.INC', 'dw')
H2.array('splcoef', coef, 's16')
rata = []
kkk = 100
for line in open(os.path.join(SRC, 'RATA.INC'), encoding='latin1'):
    line = line.split(';')[0].strip()
    if line.lower().startswith('dw'):
        rata += [int(eval(x.replace('kkk', str(kkk)))) for x in line[2:].split(',') if x.strip()]
H2.array('rata', rata, 's16')
H2.define('RATAN', len(rata) // 8)

# VECT/PLZFILL textures: kuva[y][x] = sini[(y*4 + sini[x*2]) & 511]/4 + 32,
# as level*4 (10 shade levels per face colour) for the C2P tables
def cdiv(a, b):
    q = abs(a) // abs(b)
    return q if (a >= 0) == (b > 0) else -q
sini = [int(math.sin(a / 1024.0 * math.pi * 4) * 127) for a in range(1524)]
LV = 10
# rows 0-63 are for even screen rows, 64-127 for odd ones: the same texture
# rounded a quarter level down and up, so the eye sees twice the shades
def level(v, odd):
    if v <= 0: return 0
    return max(0, min(LV - 1, int(math.floor((v - 1) * LV / 63 + (0.25 if odd else -0.25)))))
tex = []
for y in range(128):
    for x in range(256):
        v = cdiv(sini[((y & 63) * 4 + sini[x * 2]) & 511], 4) + 32
        tex.append(level(v, y >= 64) * 4)
H2.array('ktex', tex)
H2.array('kdist', [cdiv(sini[y * 8], 3) & 255 for y in range(128)])
# representative texture value of each level
H2.array('klev', [min(63, 1 + (L * 63 + 63 // 2) // LV) for L in range(LV)])
H2.define('NLEV', LV)
# face palettes (PLZFILL.C initvect), 3 x 64 entries, 6 bit
pal = [0] * 576
for a in range(1, 32): pal[a * 3:a * 3 + 3] = [0, 0, a * 2]
for a in range(32): pal[(a + 32) * 3:(a + 32) * 3 + 3] = [a * 2, a * 2, 63]
for a in range(32): pal[192 + a * 3:192 + a * 3 + 3] = [a * 2, 0, 0]
for a in range(32): pal[192 + (a + 32) * 3:192 + (a + 32) * 3 + 3] = [63, a * 2, 0]
for a in range(32): pal[384 + a * 3:384 + a * 3 + 3] = [a, 0, a * 2 // 3]
for a in range(32): pal[384 + (a + 32) * 3:384 + (a + 32) * 3 + 3] = [31 - a, a * 2, 21]
H2.array('cpal', pal)
H2.write(out)
