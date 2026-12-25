#!/usr/bin/env python3
"""MINVBALL (DOTS): sine table and where the balls are dropped."""
import sys, os, math
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import gfxconv

out = sys.argv[1]
dsin = []
for l in open(os.path.join(gfxconv.ROOT, 'DOTS/SIN1024.INC'), encoding='latin1'):
    l = l.strip()
    if l.lower().startswith('dw'):
        dsin += [int(x) for x in l[2:].split(',') if x.strip()]
isin = lambda d: dsin[d & 1023]
icos = lambda d: dsin[(d + 256) & 1023]
seed = 1


def rnd():                      # MSC rand()
    global seed
    seed = (seed * 214013 + 2531011) & 0xffffffff
    return seed >> 16 & 0x7fff


# A ball stays at the same distance from the middle; the whole scene turns
# around it.  Distances: 56 steps of 255 (all on the circles of the second
# and third pattern), then steps of 1020 for the random ones.
FINE, COARSE, STEP = 56, 10, 255
DOTN, FRAMES = 512, 2360
taul = list(range(DOTN))
for a in range(500):
    x, y = rnd() % DOTN, rnd() % DOTN
    taul[x], taul[y] = taul[y], taul[x]
dropper = 22000
f = 0
# The path of a ball until it is dropped again, DOTN frames later, depends on
# its height and speed at the start: two patterns have the same for all, the
# others drop it from PATHS - 2 heights YSTEP apart.
YTOP, YSTEP = -24600, 408
PATHS = 2 + (8000 - YTOP + YSTEP - 1) // YSTEP + 1
where, ys = [], []
for frame in range(1, FRAMES):          # the ball dropped in each 70 Hz frame
    if frame == 500:
        f = 0
    if frame < 500:
        x, y, z = isin(f * 11) * 40, icos(f * 13) * 10 - dropper, isin(f * 17) * 40
    elif frame < 900:
        x, y, z = icos(f * 15) * 55, dropper, isin(f * 15) * 55
    elif frame < 1700:
        a = int(dsin[frame & 1023] / 8)
        x, y, z = icos(f * 66) * a, 8000, isin(f * 66) * a
    else:
        x = rnd() - 16384
        y = 8000 - rnd() // 2
        z = rnd() - 16384
    if dropper > 4000:
        dropper -= 100
    f += 1
    r = math.hypot(x, z) / STEP
    level = round(r) if r < FINE - 0.5 else FINE - 1 + min(COARSE, max(1, round((r - FINE + 1) / 4)))
    where.append(level * 512 + round(math.atan2(x, z) * 256 / math.pi) % 512)
    ys.append(0 if 500 <= frame < 900 else 1 if frame < 1700 and frame >= 900 else 2 + round((y - YTOP) / YSTEP))
    assert ys[-1] < PATHS
    assert y == (4000 if ys[-1] == 0 else 8000) or ys[-1] > 1
H = gfxconv.Header('dots_data.h')
H.array('dsin', dsin + dsin[:256], 's16')
H.define('FRAMES', FRAMES)
H.define('FINE', FINE)
H.define('COARSE', COARSE)
H.define('STEP', STEP)
H.array('dottaul', taul, 'u16')
H.array('drop_at', where, 'u16')
H.define('YTOP', '(%d)' % YTOP)
H.define('YSTEP', YSTEP)
H.define('PATHS', PATHS)
H.array('drop_path', ys, 'u8')
H.write(out)
