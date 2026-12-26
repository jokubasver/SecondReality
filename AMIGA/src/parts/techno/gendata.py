#!/usr/bin/env python3
"""TECHNO: interference circle fields (a quarter of each: techno.c mirrors
them) and the troll picture, which is a file of its own (loaded while the
part runs)."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import gfxconv, omf, readp

out = sys.argv[1]
# the fields are 640 x 400, their upper left quarter is in the file; what the
# screen shows of them starts at row TOP and (in bytes) ALEFT and BLEFT
TOP, ALEFT, BLEFT = 37, 12, 6


def quarter(name, planes, left):
    _, d, _ = omf.segments(os.path.join(gfxconv.ROOT, 'TECHNO', name))
    d = bytes(d[1])
    return b''.join(d[(y * planes + p) * 40 + left:(y * planes + p + 1) * 40]
                    for p in range(planes) for y in range(TOP, 200))


H = gfxconv.Header('techno_data.h')
for n, v in (('TOP', TOP), ('ALEFT', ALEFT), ('BLEFT', BLEFT)):
    H.define(n, v)
H.array('quarter_a', quarter('_CIRCLE.OBK', 3, ALEFT))
H.array('quarter_b', quarter('_CIRCLE2.OBK', 1, BLEFT))
H.array('mirrored', bytes(int('{:08b}'.format(b)[::-1], 2) for b in range(256)))
w, h, rows, pal = readp.read(os.path.join(gfxconv.ROOT, 'MAIN/DATA/TROLL.UP'))
idx, qpal = gfxconv.picture(rows, pal, 320, 200, 32)
open(os.path.join(out, 'troll.bin'), 'wb').write(b''.join(gfxconv.planes(idx, 5, width=320)) + bytes(gfxconv.pal6(qpal)))
H.write(out)
