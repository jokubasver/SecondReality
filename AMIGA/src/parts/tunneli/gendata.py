#!/usr/bin/env python3
"""TUNNELI: circle point tables and path sines from the original data files."""
import sys, os, struct
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import gfxconv

out = sys.argv[1]
d = open(os.path.join(gfxconv.ROOT, 'TUNNELI/TUNNEL.DAT'), 'rb').read()
pts = struct.unpack('<%dh' % (138 * 64 * 2), d)
# the circles used, one for each distance 0..80 (tun_ring's size), each as
# 33 pairs of dots x, 100 +- v (the 64 dots are symmetric), from left to right
size = [16384 // (x * 7 + 95) for x in range(81)]
used = sorted(set(size[4:]))
px, pv = [], []
for r in used:
    c = [pts[(r * 64 + i) * 2:(r * 64 + i) * 2 + 2] for i in range(64)]
    for i in range(33):
        a, b = c[(48 - i) % 64], c[(48 + i) % 64]
        assert a[0] == b[0] and a[1] + b[1] == 200, (r, i, a, b)
        assert not i or a[0] >= px[-1]
        px.append(a[0])
        pv.append(abs(a[1] - 100))
s = open(os.path.join(gfxconv.ROOT, 'TUNNELI/SINIT.DAT'), 'rb').read()
sinit = struct.unpack('<4097h', s[:4097 * 2])
cosit = struct.unpack('<2049h', s[4097 * 2:4097 * 2 + 2049 * 2])
# The path: ring n is made in step n (one per 70 Hz frame) and moves on one
# slot per step from 99 to 0; slot i after step n is entry n + i.
VEKE = 1060
path = [0] * 3 * 100
for f in range(VEKE + 1):
    c = 0 if f >= VEKE - 102 else 4 if (f + 1) & 15 > 7 else 2
    path += [cosit[f & 2047] - sinit[(f * 3) & 4095] - cosit[f & 2047], sinit[(f * 2) & 4095] - cosit[f & 2047], c]
path += [0] * 3 * 100
# Shades (0..15) for the three planes.  Most rings use one plane, which is
# half the work; where rings cross, the planes add up to a lighter shade.
# The last rings are as good as black (below 5 of the VGA's 63).
CODES = [(3.6, 1), (6.5, 2), (9.4, 4), (11.6, 5), (99, 6)]
mask = []
for x in range(80, 3, -1):
    k = (x * 10 + 6) // 13                  # round(x / 1.3)
    for g in (1, 0.75):
        v = (64 - k) / 63 * 15 * g
        mask.append(0 if k == 4 or v < 1.1 else 2 * next(c for top, c in CODES if v <= top))
H = gfxconv.Header('tunneli_data.h')
H.define('CIRCLES', len(used))
H.define('VEKE', VEKE)
H.array('px', px, 's16')
H.array('pv', pv, 'u8')
H.array('circle', [used.index(size[x]) for x in range(80, 3, -1)], 'u8')
H.array('shade', mask, 'u8')
H.array('greys', [0, 2, 5, 5, 8, 10, 13, 14], 'u8')
H.array('path', path, 's16')
H.write(out)
