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
H = gfxconv.Header('tunneli_data.h')
H.define('CIRCLES', len(used))
H.array('px', px, 's16')
H.array('pv', pv, 'u8')
H.array('circle', [used.index(r) if r in used else 0 for r in size], 'u8')
H.array('sinit', sinit, 's16')
H.array('cosit', cosit, 's16')
H.write(out)
