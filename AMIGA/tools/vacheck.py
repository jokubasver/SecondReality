#!/usr/bin/env python3
"""Checks the vector animation player's decoder: runs the 68000 code in
qemu-m68k (tools/host/vaplay.c) and compares the edges of every picture with
the converter's.
  usage: vacheck.py <tag> ...   (after build.py)"""
import glob, os, pickle, re, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
gen = os.path.join(here, '../build/gen')


def check(tag):
    F, pal, time, streams = pickle.load(open([f for f in glob.glob('%s/%s_anim.*' % (gen, tag)) if not f.endswith('.h')][0], 'rb'))
    keys = int(re.search(r'_KEYS (\d+)', open('%s/%s_anim.h' % (gen, tag)).read()).group(1))
    exe = os.path.join(gen, 'vaplay_' + tag)
    subprocess.run(['m68k-linux-gnu-gcc', '-m68000', '-O1', '-static', '-DANIM="%s_anim.h"' % tag, '-DTAG=' + tag, '-DKEYS=%d' % keys,
                    '-I' + gen, '-Wa,--register-prefix-optional,--noexecstack', here + '/host/vaplay.c', here + '/../src/common/vecasm.S', '-o', exe], check=True)
    out = subprocess.run(['qemu-m68k', exe], stdout=subprocess.PIPE, check=True).stdout.decode().splitlines()
    assert len(out) == len(F) == keys
    for k, (l, f) in enumerate(zip(out, F)):
        have = []
        for q in l.split()[2:]:
            x0, y0, x1, y1, m = map(int, q.split(','))
            have.append((min((x0, y0), (x1, y1)), max((x0, y0), (x1, y1)), m))
        pos, ed = f[:2]
        want = [(min(pos[a], pos[b]), max(pos[a], pos[b]), m) for (a, b), m in ed.items()]
        assert sorted(have) == sorted(want), 'picture %d' % k
    print('%s: %d pictures ok' % (tag, len(F)))


for t in sys.argv[1:]:
    check(t)
