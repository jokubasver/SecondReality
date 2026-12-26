#!/usr/bin/env python3
"""
Convert an 8-channel Scream Tracker 3 module into an Amiga Paula register
stream plus a set of resampled 8-bit samples.

The S3M is emulated tick by tick (following the behaviour of Future Crew's
STMIK 3.00 player).  The 8 virtual voices are then mapped onto Paula's 4
hardware channels, the left ones onto channels 0/3 and the right ones onto
1/2: the choice that keeps the most of the original is searched for the song
as a whole (opt_alloc.py).  Where the part on the screen leaves the CPU time
for it, up to 4 more voices are mixed in (ringmix.py).

Outputs:
  <out>.smp  sample bank (loaded into chip RAM)
  <out>_<order>.str  one register stream per requested start order
"""
import sys, struct, math, argparse
import numpy as np
from s3m import S3M

PAULA_CLOCK = 3546895          # PAL
CIA_CLOCK = 709379             # PAL E-clock
MIN_PERIOD = 124
GAIN_MAX = 2.0
PEAK = 76                      # samples: 4.5 dB below full scale, so that a second voice fits on top
GAIN = 0.45                    # overall level, for the same reason
NT = [1712, 1616, 1524, 1440, 1356, 1280, 1208, 1140, 1076, 1016, 960, 907]
SINE = [0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
        255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24]


def st3_period(note, c2spd):
    o, n = note >> 4, note & 15
    if n > 11 or c2spd == 0:
        return None
    # (the 16 before the shift: high notes would be up to 60 cents sharp)
    return 8363 * ((NT[n] * 16) >> o) // c2spd


def period_hz(p):
    return 14317456.0 / p if p > 0 else 0.0


class Voice:
    def __init__(self):
        self.smp = 0          # 1-based sample number, 0 = none
        self.vol = 0
        self.period = 0       # base period (ST3 units)
        self.outperiod = 0
        self.outvol = 0
        self.target = 0
        self.porta_mem = 0
        self.vib_mem = 0
        self.mem = 0          # shared memory for D,E,F,I,J,K,L,Q,R,S
        self.off_mem = 0
        self.vibpos = 0
        self.playing = False
        self.pos = 0.0        # position in original sample frames
        self.trig = None      # offset (frames) if retriggered this tick
        self.retrig_cnt = 0
        self.note = 255
        self.arp = 0


class Emu:
    """Plays an S3M and yields, per tick, the state of each virtual voice."""

    def __init__(self, mod, start_order, nchan=8):
        self.m = mod
        self.nchan = nchan
        self.v = [Voice() for _ in range(nchan)]
        self.speed = mod.speed
        self.tempo = mod.tempo
        self.gvol = mod.gvol
        self.ordi = start_order
        self.row = 0
        self.tick = 0
        self.plus = 0
        self.max_pos = {}
        self.freqs = {}
        self.ended = False
        self.visited = set()
        self._seek_order(start_order, first=True)

    def _seek_order(self, oi, first=False):
        orders = self.m.orders
        self.plus = 0
        while True:
            if oi >= len(orders) or orders[oi] == 255:
                self.ended = True
                return
            if orders[oi] == 254:
                self.plus |= 2
                oi += 1
                continue
            break
        if oi + 1 < len(orders) and orders[oi + 1] == 254:
            self.plus |= 1
        self.ordi = oi
        self.pat = orders[oi]

    def _sample(self, n):
        if n <= 0 or n > len(self.m.samples):
            return None
        s = self.m.samples[n - 1]
        return s if s.pcm else None

    def _trigger(self, v, offset=0):
        s = self._sample(v.smp)
        if s is None:
            v.playing = False
            return
        if offset >= len(s.pcm):
            if s.loop:
                offset = s.loopend - 1
            else:
                v.playing = False
                return
        v.playing = True
        v.pos = float(offset)
        v.trig = offset

    def _row_tick0(self, ch, cell):
        v = self.v[ch]
        note, ins, vol, cmd, info = cell
        cmd = cmd or 0
        info = info or 0
        if cmd and info:
            if cmd == 7:
                v.porta_mem = info
            elif cmd in (8, 21):
                v.vib_mem = info
            elif cmd == 15:
                v.off_mem = info
            else:
                v.mem = info
        if cmd and not info:
            if cmd == 7: info = v.porta_mem
            elif cmd in (8, 21): info = v.vib_mem
            elif cmd == 15: info = v.off_mem
            elif cmd in (4, 5, 6, 9, 10, 11, 12, 17, 18): info = v.mem
        self.cur[ch] = (cmd, info)
        if ins:
            s = self._sample(ins)
            v.smp = ins
            if s is not None:
                v.vol = s.vol
        if note is not None and note != 255:
            if note == 254:
                v.playing = False
                v.vol = 0
            else:
                s = self._sample(v.smp)
                if s is not None:
                    p = st3_period(note, s.c2spd)
                    if p:
                        v.note = note
                        if cmd in (7, 12) and v.playing:
                            v.target = p
                        else:
                            v.period = p
                            v.target = p
                            v.vibpos = 0
                            off = (info << 8) if cmd == 15 else 0
                            self._trigger(v, off)
                            v.retrig_cnt = 0
        if vol is not None:
            v.vol = min(vol, 64)
        # tick-0 effects
        if cmd == 1 and info:
            self.speed = info
        elif cmd == 2:
            self.jump = info
        elif cmd == 3:
            self.brk = (info >> 4) * 10 + (info & 15)
        elif cmd == 20 and info >= 0x20:
            self.tempo = info

    def _effects(self, ch):
        v = self.v[ch]
        cmd, info = self.cur[ch]
        t = self.tick
        v.outperiod = v.period
        v.arp = 0
        if cmd in (4, 11, 12):          # volume slide (every tick in ST3.00)
            x, y = info >> 4, info & 15
            if y == 0:
                v.vol += x
            elif y == 15 and x:
                if t == 0: v.vol += x
            elif x == 15:
                if t == 0: v.vol -= y
            else:
                v.vol -= y              # (also with x set, as in DD7)
            v.vol = max(0, min(64, v.vol))
        if cmd in (5, 6):               # portamento down / up
            x, y = info >> 4, info & 15
            if x == 15:
                d = y * 4 if t == 0 else 0
            elif x == 14:
                d = y if t == 0 else 0
            else:
                d = info * 4 if t else 0
            v.period += d if cmd == 5 else -d
            v.period = max(56, min(32767, v.period))
            v.outperiod = v.period
        if cmd in (7, 12) and t:        # tone portamento
            sp = (v.porta_mem if cmd == 12 else info) * 4
            if v.period < v.target:
                v.period = min(v.target, v.period + sp)
            elif v.period > v.target:
                v.period = max(v.target, v.period - sp)
            v.outperiod = v.period
        if cmd in (8, 11, 21) and t:    # vibrato
            inf = v.vib_mem if cmd == 11 else info
            spd, dep = inf >> 4, inf & 15
            sv = SINE[v.vibpos & 31]
            if v.vibpos & 32: sv = -sv
            d = (sv * dep) >> (7 if cmd == 21 else 5)
            v.outperiod = v.period + d
            v.vibpos = (v.vibpos + spd) & 63
        if cmd == 10 and info:          # arpeggio
            k = t % 3
            if k == 1: v.arp = info >> 4
            elif k == 2: v.arp = info & 15
        if cmd == 17 and info & 15:     # retrig
            v.retrig_cnt += 1
            if v.retrig_cnt >= (info & 15):
                v.retrig_cnt = 0
                x = info >> 4
                vv = v.vol
                vv = {1: vv - 1, 2: vv - 2, 3: vv - 4, 4: vv - 8, 5: vv - 16, 6: vv * 2 // 3,
                      7: vv // 2, 9: vv + 1, 10: vv + 2, 11: vv + 4, 12: vv + 8, 13: vv + 16,
                      14: vv * 3 // 2, 15: vv * 2}.get(x, vv)
                v.vol = max(0, min(64, vv))
                self._trigger(v, 0)
        if cmd == 19 and (info >> 4) == 0xC and t == (info & 15):   # note cut
            v.vol = 0

    def run_tick(self):
        """Advance one tick. Returns row marker (order, row, plus) or None."""
        marker = None
        for v in self.v:
            v.trig = None
        if self.tick == 0:
            self.jump = None
            self.brk = None
            self.cur = [(0, 0)] * self.nchan
            self.delayed = {}
            rows = self.m.patterns[self.pat][self.row]
            for ch in range(self.nchan):
                cell = rows[ch]
                if cell is None:
                    continue
                cmd, info = cell[3] or 0, cell[4] or 0
                if cmd == 19 and (info >> 4) == 0xD and (info & 15):
                    self.delayed[ch] = ((info & 15), cell)
                    continue
                self._row_tick0(ch, cell)
            marker = (self.ordi, self.row, self.plus)
            self.visited.add((self.ordi, self.row))
        for ch, (dt, cell) in list(self.delayed.items()):
            if dt == self.tick:
                c = (cell[0], cell[1], cell[2], 0, 0)
                self._row_tick0(ch, c)
                del self.delayed[ch]
        for ch in range(self.nchan):
            self._effects(ch)
        # advance positions
        tickrate = self.tempo * 2 / 5.0
        out = []
        for i, v in enumerate(self.v):
            s = self._sample(v.smp)
            p = max(56, v.outperiod)
            hz = period_hz(p) * (2 ** (v.arp / 12.0)) if p else 0
            vol = v.vol * self.gvol // 64
            if v.playing and s is not None:
                if v.trig is None:
                    pass
                st = (v.smp, v.pos, hz, vol, v.trig)
                v.pos += hz / tickrate
                if v.pos >= len(s.pcm):
                    if s.loop:
                        ll = s.loopend - s.loopbeg
                        v.pos = s.loopbeg + (v.pos - s.loopbeg) % ll
                    else:
                        v.playing = False
                mp = self.max_pos.get(v.smp, 0)
                self.max_pos[v.smp] = max(mp, min(len(s.pcm), v.pos if v.playing else len(s.pcm)))
                if vol:
                    self.freqs.setdefault(v.smp, []).append(hz)
                out.append(st)
            else:
                out.append(None)
        # advance tick / row
        self.tick += 1
        if self.tick >= self.speed:
            self.tick = 0
            if self.jump is not None or self.brk is not None:
                no = self.jump if self.jump is not None else self.ordi + 1
                self.row = self.brk if self.brk is not None else 0
                if self.jump is not None and self.jump <= self.ordi:
                    self.ended = True   # backwards jump = song loop
                self._seek_order(no)
            else:
                self.row += 1
                if self.row >= 64:
                    self.row = 0
                    self._seek_order(self.ordi + 1)
        return marker, out


def simulate(mod, start_order, max_ticks=200000, stop_order=None):
    emu = Emu(mod, start_order)
    ticks = []
    while not emu.ended and len(ticks) < max_ticks:
        if stop_order is not None and emu.ordi >= stop_order and emu.tick == 0 and emu.row == 0:
            break
        mk, out = emu.run_tick()
        ticks.append((mk, out, emu.tempo))
    return emu, ticks


# ---------------------------------------------------------------- resampling
EMPHASIS = 9.0                  # treble lift, at most this many dB (0 = off)
A500_FC = 4421.0                # corner of the A500's fixed output filter


def emphasise(y, rate, lb=None, ll=0):
    """Treble lift that makes up for the A500's one-pole output filter (which
    is always on, unlike the "LED" filter) and for the droop of Paula's
    sample and hold, for a sample normally played at 'rate' Hz."""
    n = len(y)
    pad = 256
    if lb is not None:
        tail = np.concatenate([y[lb:lb + ll]] * (pad // ll + 2))[:pad]
    else:
        tail = np.zeros(pad)
    x = np.concatenate([np.zeros(pad), y, tail])
    f = np.fft.rfftfreq(len(x), 1.0 / rate)
    h = (1 + 1j * f / A500_FC) / np.sinc(f / rate)
    top = 10 ** (EMPHASIS / 20.0)
    m = np.abs(h)
    h *= (m ** -8.0 + top ** -8.0) ** (-1 / 8.0) / m
    return np.fft.irfft(np.fft.rfft(x) * h, len(x))[pad:pad + n]


def sinc_resample(x, ratio, loopbeg=None, looplen=None, taps=16):
    """Resample signed float array x by ratio (<1 shrinks).  If looped, the
    signal is extended with loop repetitions so the filter sees continuity."""
    n = len(x)
    ext = taps * 2 + 8
    if looplen:
        tail = np.concatenate([x[loopbeg:loopbeg + looplen]] * (ext // looplen + 2))[:ext]
    else:
        tail = np.zeros(ext)
    xx = np.concatenate([np.zeros(ext), x, tail])
    outn = int(round(n * ratio))
    cutoff = min(1.0, ratio) * 0.95
    t = np.arange(outn) / ratio + ext
    i0 = np.floor(t).astype(np.int64)
    frac = t - i0
    acc = np.zeros(outn)
    for k in range(-taps + 1, taps + 1):
        d = k - frac
        w = cutoff * np.sinc(cutoff * d) * (0.5 + 0.5 * np.cos(np.pi * d / taps))
        acc += xx[i0 + k] * w
    return acc


def build_samples(mod, sims, budget, verbose=True):
    """Choose per-sample rate factors to fit 'budget' bytes and make the samples."""
    used = {}
    maxpos = {}
    vols = {}
    for emu, ticks in sims:
        for mk, voices, tempo in ticks:
            for st in voices:
                if st is not None and st[3] > 0:
                    vols.setdefault(st[0], []).append(st[3])
        for k, f in emu.freqs.items():
            used.setdefault(k, []).extend(f)
        for k, p in emu.max_pos.items():
            maxpos[k] = max(maxpos.get(k, 0), p)
    info = {}
    for k in sorted(used):
        s = mod.samples[k - 1]
        f = np.array(used[k])
        fmax = np.percentile(f, 99.5)
        f90 = np.percentile(f, 90)
        if s.loop:
            ln = s.loopend
        else:
            ln = int(min(len(s.pcm), math.ceil(maxpos.get(k, len(s.pcm))) + 16))
            # trim silent tail
            a = np.frombuffer(s.pcm[:ln], dtype=np.int8).astype(np.int32)
            nz = np.nonzero(np.abs(a) > 2)[0]
            if len(nz):
                ln = min(ln, int(nz[-1]) + 2)
        info[k] = dict(s=s, fmax=fmax, f90=f90, len=ln)

    def sizes(Q):
        tot = 0
        rs = {}
        for k, d in info.items():
            r = min(1.0, Q / d['f90'], (PAULA_CLOCK / (MIN_PERIOD + 2)) / d['fmax'])
            rs[k] = r
            tot += int(d['len'] * r) + 4
        return tot, rs

    lo, hi = 1000.0, 60000.0
    tot, rs = sizes(hi)
    if tot > budget:
        for _ in range(40):
            mid = (lo + hi) / 2
            if sizes(mid)[0] > budget: hi = mid
            else: lo = mid
        tot, rs = sizes(lo)
        if verbose: print('  bandwidth Q = %.0f Hz' % lo)
    bank = bytearray(4)     # 4 zero bytes at the start = silence for Paula
    table = {}
    for k, d in sorted(info.items()):
        s = d['s']
        r = rs[k]
        x = np.frombuffer(s.pcm[:d['len']], dtype=np.int8).astype(np.float64)
        if s.loop:
            lb, ll = s.loopbeg, s.loopend - s.loopbeg
            newll = max(2, int(round(ll * r / 2)) * 2)
            r = newll / ll
            newlb = int(round(lb * r / 2)) * 2
            y = sinc_resample(x, r, lb, ll)
            y = y[:newlb + newll]
            if len(y) < newlb + newll:
                y = np.concatenate([y, np.zeros(newlb + newll - len(y))])
        else:
            y = sinc_resample(x, r)
            if len(y) & 1: y = np.concatenate([y, [0]])
            newlb = newll = 0
        if EMPHASIS and len(y) > 16:
            y = emphasise(y, float(np.median(used[k])) * r, newlb if newll else None, newll)
        # normalise towards full scale (less quantisation noise), Paula
        # volume compensates; limited so that typical volumes stay >= 16.
        # Below 1 (peaks of the emphasised treble) as far as the loudest
        # note leaves room in the volume register; what is left is clipped
        peak = max(1.0, float(np.max(np.abs(y))) if len(y) else 1.0)
        medvol = float(np.median(vols.get(k, [64])))
        g = min(PEAK / peak, GAIN_MAX, max(1.0, medvol / 16.0))
        g = max(g, GAIN * float(np.max(vols.get(k, [64]))) / 64.0)
        y = np.clip(np.round(y * g), -128, 127).astype(np.int8)
        if len(y) < 2:
            y = np.zeros(2, dtype=np.int8)
        off = len(bank)
        bank += y.tobytes()
        if len(bank) & 1: bank += b'\0'
        table[k] = dict(off=off, len=len(y), lb=newlb, ll=newll, r=r, g=g)
        if verbose:
            print('  smp %2d %-28s %6d -> %6d  r=%.3f g=%.2f fmax=%.0f%s' % (
                k, s.name[:28], len(s.pcm), len(y), r, g, d['fmax'], ' loop' if s.loop else ''))
    return bank, table


# ---------------------------------------------------------------- output
def write_chunked(path, recs, chunk=4096, allmix=False):
    """Container: 'SRSM', u16 nchunks, u16 maxchunk, u16 1 if most of it is mixed
    by the CPU, u16 0, u32 offsets[n+1] (from the file start), packed chunks.
    Every chunk ends with 0x81 (continue in next chunk) except the last (0x80)."""
    import subprocess, tempfile, os
    chunks = []
    cur = bytearray()
    for r in recs:
        if len(cur) + len(r) + 1 > chunk:
            chunks.append(bytes(cur) + b'\x81')
            cur = bytearray()
        cur += r
    chunks.append(bytes(cur) + b'\x80')
    packed = []
    for c in chunks:
        with tempfile.TemporaryDirectory() as td:
            fi, fo = os.path.join(td, 'i'), os.path.join(td, 'o')
            open(fi, 'wb').write(c)
            subprocess.run([os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lzpack'), fi, fo],
                           check=True, capture_output=True)
            p = open(fo, 'rb').read()
            if len(p) & 1: p += b'\0'
            packed.append(p)
    hdr = 4 + 8 + 4 * (len(chunks) + 1)
    offs = []
    o = hdr
    for p in packed:
        offs.append(o); o += len(p)
    offs.append(o)
    data = b'SRSM' + struct.pack('>HHHH', len(chunks), max(map(len, chunks)), allmix, 0) + \
        b''.join(struct.pack('>I', x) for x in offs) + b''.join(packed)
    open(path, 'wb').write(data)
    return len(data)


def write_bank(path, bank, table):
    """Bank file: u16 count, then per sample: u32 offset, u16 len/2, u16 loopstart/2,
       u16 looplen/2 (0 = one-shot); then PCM data (offsets are from the start of the
       PCM area, which begins right after the table)."""
    ks = sorted(table)
    hdr = struct.pack('>H', len(ks))
    for k in ks:
        t = table[k]
        hdr += struct.pack('>IHHH', t['off'], t['len'] // 2, t['lb'] // 2, t['ll'] // 2)
    if len(hdr) & 3: hdr += b'\0' * (4 - (len(hdr) & 3))
    open(path, 'wb').write(hdr + bank)
    return len(hdr) + len(bank)


def last_use(ticks):
    """sample -> last order in which it is heard"""
    last, o = {}, 0
    for mk, voices, tempo in ticks:
        if mk: o = mk[0]
        for st in voices:
            if st is not None and st[3] > 0:
                last[st[0]] = max(last.get(st[0], 0), o)
    return last


def part_of_bank(bank, table, ticks):
    """The samples heard from one start of the song, those needed longest
    first, so that the bank can be cut short while the song goes on."""
    last = last_use(ticks)
    b, t = bytearray(4), {}             # (4 zero bytes = silence for Paula)
    for k in sorted(last, key=lambda k: (-last[k], k)):
        if k in table:
            q = table[k]
            t[k] = dict(q, off=len(b), last=last[k])
            b += bank[q['off']:q['off'] + q['len'] + (q['len'] & 1)]
    return b, t


def trims(table, least=2048):
    """[(order, bank file bytes still needed from then on), ...]"""
    hdr = 2 + 10 * len(table)
    hdr += -hdr & 3
    out, have = [], max(t['off'] + t['len'] for t in table.values())
    for order in range(1, max(t['last'] for t in table.values()) + 2):
        end = max([4] + [t['off'] + t['len'] for t in table.values() if t['last'] >= order])
        if have - end >= least and end > 4:
            out.append((order, hdr + ((end + 1) & ~1)))
            have = end
    return out


def write_wav(path, sides, rate=44100):
    import wave
    pcm = np.clip(np.stack(sides, 1) / 128.0 * 0.8 * 32767, -32768, 32767).astype('<i2')
    w = wave.open(path, 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
    w.writeframes(pcm.tobytes()); w.close()


def alias_inverted(mod, verbose=True):
    """The S3Ms carry phase-inverted copies of some samples for their Dolby
    Surround effect.  Paula has no surround: play the original instead (one
    copy in memory, and the allocator sees them as the same sound)."""
    import numpy as np
    alias = {}
    smp = mod.samples
    for b in range(len(smp)):
        if not smp[b].pcm:
            continue
        y = np.frombuffer(smp[b].pcm, dtype=np.int8).astype(np.int32)
        for a in range(b):
            A, B = smp[a], smp[b]
            if a + 1 in alias or not A.pcm or len(A.pcm) != len(B.pcm) or A.c2spd != B.c2spd or \
                    A.loop != B.loop or (A.loop and (A.loopbeg, A.loopend) != (B.loopbeg, B.loopend)):
                continue
            x = np.frombuffer(A.pcm, dtype=np.int8).astype(np.int32)
            if np.all((x + y == 0) | (x + y == -1)):
                alias[b + 1] = a + 1
                break
    for pat in mod.patterns:
        for row in pat:
            for ch, c in enumerate(row):
                if c and c[1] in alias:
                    row[ch] = (c[0], alias[c[1]], c[2], c[3], c[4])
    if verbose and alias:
        print('  inverted copies played as originals:', ', '.join('%d->%d' % kv for kv in sorted(alias.items())))
    return alias


def channel_map(mod):
    """virtual voice index -> S3M channel; left voices even, right odd"""
    order = [i for i, c in enumerate(mod.chset) if c < 16]
    lefts = [ch for ch in order if mod.chset[ch] < 8]
    rights = [ch for ch in order if 8 <= mod.chset[ch] < 16]
    chmap = [None] * 8
    for i, ch in enumerate(lefts[:4]): chmap[i * 2] = ch
    for i, ch in enumerate(rights[:4]): chmap[i * 2 + 1] = ch
    return chmap


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('s3m')
    ap.add_argument('out')
    ap.add_argument('--orders', default='0')
    ap.add_argument('--budget', type=int, default=240000)
    ap.add_argument('--wav', action='store_true')
    ap.add_argument('--mix', default='', help='where the CPU adds voices: per start order (separated by /) '
                    'a list of first-last order:voices:percent of the CPU')
    ap.add_argument('--all8', action='store_true',
                    help='also write <out>8_<order>.str with all 8 voices everywhere (accelerated machines)')
    a = ap.parse_args()
    import ringmix
    mod = S3M(a.s3m)
    alias_inverted(mod)
    chmap = channel_map(mod)
    starts = []
    stops = []
    for x in a.orders.split(','):
        if '-' in x:
            b, e = x.split('-'); starts.append(int(b)); stops.append(int(e))
        else:
            starts.append(int(x)); stops.append(None)
    sims = []
    for so, sto in zip(starts, stops):
        emu, ticks = simulate(mod, so, stop_order=sto)
        secs = sum(1.0 / (t[2] * 2 / 5.0) for t in ticks)
        print('order %d: %d ticks, %.1f s' % (so, len(ticks), secs))
        sims.append((emu, ticks))
    bank, table = build_samples(mod, sims, a.budget)
    mixes = (a.mix.split('/') + [''] * len(starts))[:len(starts)]
    whole = bank, table
    for so, (emu, ticks), mix in zip(starts, sims, mixes):
        bank, table = part_of_bank(*whole, ticks)
        size = write_bank('%s_%d.smp' % (a.out, so), bank, table)
        cut = trims(table)
        print('bank from order %d: %d bytes; needed later:' % (so, size), ', '.join('%d: %d' % c for c in cut))
        open('%s_%d.trim' % (a.out, so), 'w').write(''.join('%d %d\n' % c for c in cut))
        for name, spec, worth in [('', mix, 0.3)] + ([('8', '0-255:4:999', 0.0)] if a.all8 else []):
            notes, rings = ringmix.arrange(mod, ticks, table, bank, chmap, spec, GAIN, worth)
            recs = ringmix.encode(notes, rings, ticks, table)
            st = write_chunked('%s%s_%d.str' % (a.out, name, so), recs, allmix=name == '8')
            print('%sstream from order %d: %d bytes raw, %d chunked+packed' %
                  ('8 voice ' if name else '', so, sum(map(len, recs)), st))
            if a.wav:
                at = np.round(np.cumsum([0] + [44100 * 5 * (ringmix.latch(t[2]) + 1) / PAULA_CLOCK for t in ticks])).astype(int)
                write_wav('%s%s_%d.wav' % (a.out, name, so),
                          ringmix.render(notes, rings, ticks, table, bank, np.diff(at), 44100))


if __name__ == '__main__':
    main()
