#!/usr/bin/env python3
"""Checks the vector animation player's decoder: runs it on the PC
(tools/host/vaplay.c, with the address and undefined behaviour sanitizers)
and compares the lines it would draw with the converter's key frames.
  usage: vacheck.py <tag> <planes> [fields per picture]   (after build.py)"""
import glob, os, pickle, subprocess, sys
import numpy as np
from scipy.optimize import linear_sum_assignment
here = os.path.dirname(os.path.abspath(__file__))
gen = os.path.join(here, '../build/gen')


def check(tag, planes, step):
    F, pal, code, S = pickle.load(open([f for f in glob.glob('%s/%s_anim.*' % (gen, tag)) if not f.endswith('.h')][0], 'rb'))
    fields = [int(l.split()[2]) for l in open('%s/%s_anim.h' % (gen, tag)) if '_FIELDS' in l][0]
    exe = os.path.join(gen, 'vaplay_' + tag)
    subprocess.run(['gcc', '-g', '-fsanitize=address,undefined', '-fno-sanitize=shift', '-w', '-DNO_HOOK',
                    '-DANIM="%s_anim.h"' % tag, '-DPRE=' + tag, '-DUP=' + tag.upper(), '-DPLANES=%d' % planes,
                    '-I' + here + '/host', '-I' + here + '/../src/common', '-I' + gen, here + '/host/vaplay.c', '-o', exe], check=True)
    out = subprocess.run([exe, str(step)], stdout=subprocess.PIPE, check=True).stdout.decode().splitlines()
    pics = []
    for l in out:
        if l[0] == 'p':
            pics.append((int(l.split()[1]), l.split()[3:], []))
        else:
            pics[-1][2].append(tuple(map(int, l.split())))
    n = off = 0
    for f, head, lines in pics:
        k, j = divmod(f, fields)
        pos, tgt, ed, dead, op = F[k]
        assert head[:1 << planes][0] == '0' and len(lines) == len(ed), (f, len(lines), len(ed))
        p = {s: tuple((2 * (pos[s][i] * fields + (tgt[s][i] - pos[s][i]) * j) + fields) // (2 * fields) for i in (0, 1)) for s in pos}
        # pair the lines up: exact on key frames, one pixel off by rounding is
        # fine in between
        want = np.array([(m * 1000,) + min(p[a] + p[b], p[b] + p[a]) for (a, b), m in ed.items()], int).reshape(-1, 5)
        have = np.array([(m * 1000, a, b, c, d) for a, b, c, d, m in lines], int).reshape(-1, 5)
        turned = have[:, (0, 3, 4, 1, 2)]
        D = np.minimum(abs(want[:, None] - have[None]).max(2), abs(want[:, None] - turned[None]).max(2))
        r, c = linear_sum_assignment(np.minimum(D, 3) ** 2)
        worst = D[r, c].max() if len(r) else 0
        assert worst <= (1 if j else 0), (f, [(want[a], have[b]) for a, b in zip(r, c) if D[a, b] > 1])
        n += len(lines)
        off += int((D[r, c] > 0).sum())
        for s, c in enumerate(pal[k]):
            assert int(head[code[s]], 16) == c[0] << 8 | c[1] << 4 | c[2], (f, s)
    print('%s, a picture every %d fields: %d pictures, %d lines, %d one pixel off by rounding' % (tag, step, len(pics), n, off))


for st in map(int, sys.argv[3:] or ('1', '2', '3', '7', '20')):
    check(sys.argv[1], int(sys.argv[2]), st)
