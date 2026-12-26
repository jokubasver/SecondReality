#!/usr/bin/env python3
"""PAM (planet explosion): FLI frames -> pictures to put over the horizon."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import subprocess, tempfile
import numpy as np
import gfxconv, horizon, fli, visu2c

out = sys.argv[1]
w, h, frames = fli.read(os.path.join(gfxconv.ROOT, 'PAM/PRAX4.FLI'))
bgfli = frames[0][1]
idx, bgpal, _ = horizon.alku_horizon()
bgrows = [[0] * 320 for _ in range(200)]
for y in range(150):
    bgrows[y + 25] = idx[y][320:640]

H = gfxconv.Header('pam_data.h')


def pack(raw):
    with tempfile.TemporaryDirectory() as td:
        fi, fo = os.path.join(td, 'i'), os.path.join(td, 'o')
        open(fi, 'wb').write(raw)
        subprocess.run([os.path.join(gfxconv.ROOT, 'AMIGA/tools/lzpack'), fi, fo], check=True, capture_output=True)
        p = open(fo, 'rb').read()
    return p + bytes(len(p) & 1)


# Every picture of the explosion: the rectangle (whole words) that differs
# from the background, 4 planes of 15 colours of its own (0 = background).
blob, packed, index, pals = 0, bytearray(), [], []
bgpix = np.array(list(bgfli), np.uint8).reshape(h, w)
last = None
for k in range(1, 40):
    pal, pix = frames[k]
    pix = np.array(list(pix), np.uint8).reshape(h, w)
    d = pix != bgpix
    ys, xs = np.nonzero(d.any(1))[0], np.nonzero(d.any(0))[0]
    y0, y1, x0, x1 = ys[0], ys[-1] + 1, xs[0] // 16, xs[-1] // 16 + 1
    if last:                    # (a picture covers the one before the last)
        assert y0 <= last[0] and y1 >= last[1] and x0 <= last[2] and x1 >= last[3]
    last = (y0, y1, x0, x1)
    hist = {i: int(n) for i, n in enumerate(np.bincount(pix[d], minlength=256)) if n}
    col = [(0, 0, 0)] + visu2c.cluster_colors(hist, [tuple(v >> 2 for v in c) for c in pal], 15)
    col += [(0, 0, 0)] * (16 - len(col))
    pals += col
    lut = np.zeros(256, np.uint8)
    for i in hist:
        lut[i] = min(range(1, 16), key=lambda j: sum((a - b) ** 2 for a, b in zip(pal[i], col[j])))
    img = np.where(d, lut[pix], 0)[y0:y1, x0 * 16:x1 * 16].astype(np.uint8)
    raw = b''.join(np.packbits(img >> p & 1, axis=1).tobytes() for p in range(4))
    p = pack(raw)
    index += [len(packed) >> 16, len(packed) & 0xffff, 0, 0, y0, y1 - y0, x0, x1 - x0]
    packed += p
    blob += len(raw)
H.array('pam_packed', packed)
H.array('pam_index', [int(v) for v in index], 'u16')
H.array('pam_pals', gfxconv.pal6(pals))
print('packed pictures', len(packed), 'unpacked', blob)
pl = gfxconv.planes(bgrows, 4, width=320)
H.array('pam_bg', pack(b''.join(pl)))
H.array('pam_pal', gfxconv.pal6(list(bgpal)))
H.write(out)
