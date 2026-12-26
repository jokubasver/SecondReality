"""
Best possible choice of the voices to play for the whole song (see valloc.c).

A voice's worth depends on what else is playing: a note masked by louder
ones in the same frequency range can go, a quiet one with a range of its own
should stay.  Each voice is rendered on its own, analysed in 24 mel bands
per tick, and the search minimises the loudness error of the kept set
against the full mix in both ears.
"""
import os, ctypes, subprocess, tempfile
import numpy as np

RATE = 32000
NB = 24
NEAR, FAR = 0.85 ** 2, 0.15 ** 2    # energy of a voice in its own and the other ear
P = 0.25                            # loudness exponent
# costs (in units of loudness) of leaving out a note, stopping one early,
# starting one late and playing one on the other side
MISS, CUT, LATE, CROSS = 3.0, 4.0, 6.0, 4.0
DRUM = 4.0                          # leaving out a drum costs so much more
HOLE = 3.0                          # playing only some of the notes of a line


def lib():
    here = os.path.dirname(os.path.abspath(__file__))
    so = os.path.join(tempfile.mkdtemp(), 'valloc.so')
    subprocess.run(['gcc', '-O3', '-ffast-math', '-march=native', '-shared', '-fPIC', '-o', so,
                    os.path.join(here, 'valloc.c'), '-lm'], check=True)
    return ctypes.CDLL(so)


def render_ref(mod, ticks, chmap):
    smps = {}
    out = []
    for mk, voices, tempo in ticks:
        n = int(round(RATE / (tempo * 2 / 5.0)))
        buf = np.zeros(n, np.float32)
        for ch in chmap:
            if ch is None:
                continue
            st = voices[ch]
            if st is None:
                continue
            smp, pos, hz, vol, trig = st
            s = mod.samples[smp - 1]
            a = smps.get(smp)
            if a is None:
                a = smps[smp] = np.frombuffer(s.pcm, dtype=np.int8).astype(np.float32)
            idx = pos + hz / RATE * np.arange(n)
            if s.loop:
                ll = s.loopend - s.loopbeg
                idx = np.where(idx >= s.loopend, s.loopbeg + (idx - s.loopbeg) % ll, idx)
            ok = idx < len(a) - 1
            i0 = np.clip(idx.astype(np.int64), 0, len(a) - 2)
            fr = idx - i0
            sig = (a[i0] * (1 - fr) + a[i0 + 1] * fr) * ok
            buf += sig * vol / 64.0
        out.append(buf)
    return np.concatenate(out) / 2.0      # 8 voices -> same scale as 4


def band_energies(mod, ticks, chmap):
    """E[tick, voice, band]"""
    N = 2048
    mel = np.linspace(2595 * np.log10(1 + 50 / 700), 2595 * np.log10(1 + 14000 / 700), NB + 1)
    edge = 700 * (10 ** (mel / 2595) - 1)
    f = np.fft.rfftfreq(N, 1 / RATE)
    W = np.zeros((len(f), NB), np.float32)
    for b in range(NB):
        k = (f >= edge[b]) & (f < edge[b + 1])
        W[k, b] = 1.0 / max(1, k.sum()) ** 0.5
    n = np.array([int(round(RATE / (t[2] * 2 / 5.0))) for t in ticks])
    mid = np.cumsum(n) - n // 2
    win = np.hanning(N).astype(np.float32)
    E = np.zeros((len(ticks), 8, NB), np.float32)
    for vi in range(8):
        if chmap[vi] is None:
            continue
        x = render_ref(mod, ticks, [chmap[vi]]).astype(np.float32)
        x = np.concatenate([np.zeros(N // 2, np.float32), x, np.zeros(N, np.float32)])
        for i in range(0, len(ticks), 2000):
            fr = x[mid[i:i + 2000, None] + np.arange(N)] * win
            E[i:i + 2000, vi] = (np.abs(np.fft.rfft(fr, axis=1)) ** 2).astype(np.float32) @ W
    return E


def drums(ticks):
    """the samples that are nearly always played at the same pitch"""
    import collections
    pitch, prev = collections.defaultdict(collections.Counter), {}
    for mk, voices, tempo in ticks:
        for ch, st in enumerate(voices):
            if st is not None and st[4] is not None:
                pitch[st[0]][int(round(st[2]))] += 1
    return set(k for k, c in pitch.items() if sum(c.values()) >= 20 and max(c.values()) > 0.7 * sum(c.values()))


def choose(mod, ticks, table, chmap, E=None, par=None, cap=None, xc=1.0):
    """out[tick, voice]: 0 off, 1 left, 2 right.  cap[tick]: voices the CPU can
    add to the 4 that Paula plays, xc: what each of them must be worth"""
    par = dict(dict(miss=MISS, cut=CUT, late=LATE, cross=CROSS, p=P, drum=DRUM, hole=HOLE), **(par or {}))
    if E is None:
        E = band_energies(mod, ticks, chmap)
    nt = len(ticks)
    E = E / (np.percentile(E.sum((1, 2)), 95) / NB) + 0
    trig = np.full((nt, 8), 2, np.uint8)
    for vi in range(8):
        ch = chmap[vi]
        if ch is None:
            continue
        prev = None
        for t in range(nt):
            st = ticks[t][1][ch]
            if st is None or st[0] not in table:
                prev = None
                continue
            new = prev is None or st[4] is not None or st[0] != prev
            trig[t, vi] = 1 if new else 0
            prev = st[0]
    # how audible is the voice at a tick: its loudness given everything else
    tot = E.sum(1, keepdims=True)
    aud = (tot ** par['p'] - np.maximum(tot - E, 0) ** par['p']).sum(2)
    alone = (E ** par['p']).sum(2)
    a = 0.5 * aud + 0.15 * alone
    a = np.maximum(a, np.concatenate([a[1:], a[-1:]]))
    # a note that follows another one of the same sample in its voice
    dr = [k for k in drums(ticks) if not mod.samples[k - 1].loop]
    line = np.zeros((nt, 8), np.float32)
    w = np.ones((nt, 8), np.float32)
    for vi in range(8):
        for t in range(nt):
            st = ticks[t][1][chmap[vi]] if chmap[vi] is not None else None
            if st is None: continue
            if st[0] in dr: w[t, vi] = par['drum']
            b = ticks[t - 1][1][chmap[vi]] if t else None
            line[t, vi] = b is not None and b[0] == st[0]
    c = np.ascontiguousarray
    out = np.zeros((nt, 8), np.uint8)
    fp = ctypes.POINTER(ctypes.c_float); up = ctypes.POINTER(ctypes.c_ubyte)
    fl = lambda x: c(x, np.float32)
    args = [fl(E), fl(a * w * par['miss']), fl(a * par['cut']), fl(a * par['late']), fl(a * line * par['hole'])]
    fc = ctypes.c_float
    cap = c(np.zeros(nt) if cap is None else cap, np.uint8)
    xc = fl(np.broadcast_to(xc, nt))
    r = lib().pick_voices(nt, NB, *[x.ctypes.data_as(fp) for x in args], c(trig).ctypes.data_as(up),
                     cap.ctypes.data_as(up), xc.ctypes.data_as(fp),
                     fc(NEAR), fc(FAR), fc(par['cross']), out.ctypes.data_as(up))
    if r:
        raise SystemExit('valloc failed')
    return out
