"""
Best possible choice of 4 out of 8 voices for the whole song (see valloc.c).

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


def lib():
    here = os.path.dirname(os.path.abspath(__file__))
    so = os.path.join(tempfile.mkdtemp(), 'valloc.so')
    subprocess.run(['gcc', '-O3', '-ffast-math', '-march=native', '-shared', '-fPIC', '-o', so,
                    os.path.join(here, 'valloc.c'), '-lm'], check=True)
    return ctypes.CDLL(so)


def band_energies(mod, ticks, chmap):
    """E[tick, voice, band]"""
    import musdiff as MD
    old, MD.RATE = MD.RATE, RATE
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
        x = MD.render_ref(mod, ticks, [chmap[vi]]).astype(np.float32)
        x = np.concatenate([np.zeros(N // 2, np.float32), x, np.zeros(N, np.float32)])
        for i in range(0, len(ticks), 2000):
            fr = x[mid[i:i + 2000, None] + np.arange(N)] * win
            E[i:i + 2000, vi] = (np.abs(np.fft.rfft(fr, axis=1)) ** 2).astype(np.float32) @ W
    MD.RATE = old
    return E


def choose(mod, ticks, table, chmap, E=None, par=None, pairs=None):
    """out[tick, voice]: 0 off, 1 left, 2 right"""
    par = dict(dict(miss=MISS, cut=CUT, late=LATE, cross=CROSS, p=P), **(par or {}))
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
    c = np.ascontiguousarray
    out = np.zeros((nt, 8), np.uint8)
    fp = ctypes.POINTER(ctypes.c_float); up = ctypes.POINTER(ctypes.c_ubyte)
    fl = lambda x: c(x, np.float32)
    args = [fl(E), fl(a * par['miss']), fl(a * par['cut']), fl(a * par['late'])]
    fc = ctypes.c_float
    r = lib().pick_voices(nt, NB, *[x.ctypes.data_as(fp) for x in args], c(trig).ctypes.data_as(up),
                     None if pairs is None else c(pairs, np.uint16).ctypes.data_as(ctypes.POINTER(ctypes.c_ushort)),
                     fc(NEAR), fc(FAR), fc(par['cross']), out.ctypes.data_as(up))
    if r:
        raise SystemExit('valloc failed')
    return out


def allocate(mod, ticks, table, chmap, E=None, par=None):
    out = choose(mod, ticks, table, chmap, E, par)
    # voices to channels: a voice keeps its channel for as long as it is on
    res_all = []
    chan = [None] * 4
    for t, (mk, voices, tempo) in enumerate(ticks):
        for p in range(4):
            v = chan[p]
            if v is not None and out[t, v] != (1 if p in (0, 3) else 2):
                chan[p] = None
        started = set()
        for v in range(8):
            if out[t, v] and v not in chan:
                free = [p for p in ((0, 3) if out[t, v] == 1 else (1, 2)) if chan[p] is None]
                chan[free[0]] = v
                started.add(v)
        res = [None] * 8
        for p in range(4):
            v = chan[p]
            if v is None:
                continue
            smp, pos, hz, vol, tr = voices[chmap[v]]
            if v in started and tr is None:
                tr = int(pos)
            res[p] = (smp, pos, hz, vol, tr, v)
        res_all.append((mk, res, tempo))
    return res_all
