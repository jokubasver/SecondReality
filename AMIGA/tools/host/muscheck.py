#!/usr/bin/env python3
"""Compares what the player and mixer (real 68000 code, tools/host/musplay.c
in qemu) put into the rings with what the converter expects.
  usage: muscheck.py music(0|1) start-index [8] bank.smp stream.str"""
import sys, os, subprocess, tempfile, contextlib, io
import numpy as np
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, '..'))
import manifest, ringmix, s3m2paula as S
from s3m import S3M
root = os.path.join(here, '../..')
n, i = int(sys.argv[1]), int(sys.argv[2])
all8 = sys.argv[3] == '8'
bankf, strf = sys.argv[-2:]
name, s3m, orders, budget, opts = manifest.MUSIC[n]
B = tempfile.mkdtemp()
obj = []
for f in ('tools/host/musplay.c', 'src/kernel/mixer.c', 'src/kernel/mixasm.S', 'src/kernel/unlz.S'):
    obj.append('%s/%d.o' % (B, len(obj)))
    subprocess.run(['m68k-linux-gnu-as', '-m68000', '--register-prefix-optional', '--noexecstack', '-o', obj[-1], f] if f.endswith('.S') else
                   ['m68k-linux-gnu-gcc', '-m68000', '-O2', '-fno-builtin', '-w', '-Isrc/kernel', '-Ibuild/gen', '-c', '-o', obj[-1], f], cwd=root, check=True)
subprocess.run(['m68k-linux-gnu-gcc', '-static', '-m68000', '-o', B + '/musplay'] + obj, check=True)
subprocess.run(['qemu-m68k', B + '/musplay', os.path.abspath(bankf), os.path.abspath(strf), B + '/out'], check=True)
with contextlib.redirect_stdout(io.StringIO()):
    mod = S3M(os.path.join(root, s3m))
    S.alias_inverted(mod)
    sims = [S.simulate(mod, int(o)) for o in orders.split(',')]
    whole = S.build_samples(mod, sims, budget)
    ticks = sims[i][1]
    bank, table = S.part_of_bank(*whole, ticks)
    mix = '0-255:4:999' if all8 else (opts[2].split('/') + [''] * 9)[i]
    notes, rings = ringmix.arrange(mod, ticks, table, bank, S.channel_map(mod), mix, S.GAIN, 0.0 if all8 else 0.3)
d, p, played = open(B + '/out', 'rb').read(), 0, []
while p < len(d):
    row = []
    for c in range(4):
        per, vol, k = np.frombuffer(d, '>u2', 3, p)
        row.append((int(per), int(vol) >> 8, np.frombuffer(d, np.int8, int(k), p + 6)))
        p += 6 + int(k)
    played.append(row)
good = bad = 0
for c in range(4):
    ts = sorted(rings[c])
    starts = [t for t in ts if rings[c][t][4]] + [None]
    for a, b in zip(starts, starts[1:]):
        t = [q for q in ts if q >= a and (b is None or q < b)]
        want = np.concatenate([rings[c][q][3] for q in t])
        best = 1e9
        for lag in (0, 1):
            got = np.concatenate([played[q + lag][c][2] for q in t if q + lag < len(played)] or [np.zeros(0)])
            m = min(len(got), len(want)) - 8
            if m > 0: best = min(best, int((got[:m] != want[:m]).sum()))
        good += len(want)
        bad += best if best < 1e9 else 0
print('%s: %d ring samples, %d differ' % (os.path.basename(strf), good, bad))
sys.exit(bad > 0)
