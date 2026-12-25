"""
More than 4 voices on a stock A500: the CPU adds a second voice to a Paula
channel where the part on the screen leaves it time.

Such a channel loops over a small buffer (the ring).  Every music tick the
CPU writes exactly the samples Paula plays in the next one: the tick timer
and Paula run from the same clock, so their number is known in advance.  The
channel runs at the rate of its faster voice, which is copied sample by
sample; only the other one has to be resampled.  Voices start and end within
the running ring, without a gap.

Everything the CPU has to know is worked out here: which note plays on which
channel, the channel's period and volume, and each voice's step and volume
(plan).  render() does exactly what src/kernel/mixer.c does.
"""
import numpy as np

PAULA_CLOCK = 3546895
CIA_CLOCK = 709379
MIN_PERIOD = 124
RING = 1024
RING_MIN = 150          # fastest ring: two ticks have to fit
SIDES = {1: (0, 3), 2: (1, 2)}
CONTENTION = 1.2        # the display takes its share of the bus


def latch(tempo):
    return int(round(CIA_CLOCK / (tempo * 2 / 5.0)))


class Note:
    __slots__ = ('v', 'side', 't0', 't1', 'smp', 'off', 'ch', 'slot', 'ring', 'per', 'rate', 'w', 'ends')


def notes_of(ticks, out, chmap, table, gain):
    """the notes as played: list of Note, by start"""
    res = []
    nt = len(ticks)
    for v in range(8):
        cur = None
        for t in range(nt):
            st = ticks[t][1][chmap[v]] if out[t, v] else None
            if st is not None and st[0] not in table:
                st = None
            if st is None:
                cur = None
                continue
            smp, pos, hz, vol, trig = st[:5]
            tb = table[smp]
            if cur is None or trig is not None or smp != cur.smp or out[t, v] != cur.side:
                off = int((trig if trig is not None else pos) * tb['r']) // 2 * 2
                if off >= tb['len'] - 2:
                    if not tb['ll']:
                        cur = None
                        continue
                    off = tb['lb']
                cur = Note()
                cur.v, cur.side, cur.t0, cur.t1, cur.smp, cur.off = v, int(out[t, v]), t, t, smp, off
                cur.per, cur.rate, cur.w, cur.ring, cur.ends = [], [], [], False, False
                res.append(cur)
            per = int(round(PAULA_CLOCK / (hz * tb['r']))) if hz > 0 else 65535
            cur.per.append(max(MIN_PERIOD, min(65535, per)))
            cur.rate.append(hz * tb['r'])
            # (volume slides in steps of up to 0.4 dB: a smaller stream)
            w = gain * vol / 64.0 / tb['g']
            cur.w.append(cur.w[-1] if cur.w and abs(w - cur.w[-1]) < 0.05 * cur.w[-1] else w)
            cur.t1 = t + 1
    # one-shot notes end with their sample
    for n in res:
        tb = table[n.smp]
        if tb['ll']:
            continue
        left = (tb['len'] - n.off)
        for i, p in enumerate(n.per):
            left -= 5 * (latch(ticks[n.t0 + i][2]) + 1) / p
            if left <= 0:
                n.t1, n.ends = n.t0 + i + 1, True
                n.per, n.rate, n.w = n.per[:i + 1], n.rate[:i + 1], n.w[:i + 1]
                break
    res.sort(key=lambda n: (n.t0, n.per[0]))
    return res


def place(notes):
    """gives the notes channels; two that overlap on one make it a ring"""
    on = {c: [] for c in range(4)}
    last = {c: -1 for c in range(4)}
    for n in notes:
        best = None
        for c in SIDES[n.side]:
            on[c] = [m for m in on[c] if m.t1 > n.t0]
            if len(on[c]) >= 2:
                continue
            if not on[c]:
                key = (0, last[c])
            else:
                m = on[c][0]
                both = min(m.t1, n.t1) - n.t0
                r = np.log2(max(m.per[-1], n.per[0]) / min(m.per[-1], n.per[0]))
                key = (1, both * (1 + r) / min(m.per[-1], n.per[0]))
            if best is None or key < best[0]:
                best = (key, c)
        if best is None:
            n.ch = None
            continue
        c = n.ch = best[1]
        n.slot = 0 if not on[c] or on[c][0].slot else 1
        on[c].append(n)
        last[c] = max(last[c], n.t1)
    notes = [n for n in notes if n.ch is not None]
    # overlapping notes form a cluster that is played from the ring
    clusters = []
    for c in range(4):
        cur, end = [], -1
        for n in [n for n in notes if n.ch == c]:
            if n.t0 >= end:
                if len(cur) > 1: clusters.append((c, cur))
                cur, end = [], -1
            cur.append(n)
            end = max(end, n.t1)
        if len(cur) > 1: clusters.append((c, cur))
    for c, cl in clusters:
        for n in cl: n.ring = True
    return notes, clusters


VT = np.array([[(s * q + 16) >> 5 for s in range(-128, 128)] for q in range(33)], np.int16)


class Slot:
    """a voice in the ring, as in mixer.c"""
    def __init__(s, note, table, pcm):
        tb = table[note.smp]
        s.a = pcm[note.smp]
        s.pos = note.off << 16
        s.ll = tb['ll'] << 16
        s.end = (tb['lb'] + tb['ll'] if tb['ll'] else tb['len']) << 16
        s.on = True
        s.step = 0

    def align(s, step, wr):
        """the copied voice starts on an even address where the ring does"""
        if step == 0x1000 and (s.pos >> 16 ^ wr) & 1 and s.pos + 0x10000 < s.end:
            s.pos += 0x10000

    def run(s, step, n):
        """the next n samples (int16, before the volume)"""
        if not s.on:
            return np.zeros(n, np.int16)
        p = s.pos + step * np.arange(n + 1, dtype=np.int64)
        if s.ll:
            over = p >= s.end
            p = np.where(over, s.end - s.ll + (p - s.end) % s.ll, p)
            r = s.a[p[:n] >> 16]
        else:
            r = np.where(p[:n] < s.end, s.a[np.minimum(p[:n] >> 16, len(s.a) - 1)], 0)
            if p[n] >= s.end: s.on = False
        s.pos = int(p[n])
        return r


def fits(y):
    return y.min() >= -128 and y.max() <= 127


def ring_step(pc, per, rate, last):
    """4.12, 0x1000 exactly for the voice that sets the rate; changes of
    less than 3 cents are left out"""
    if per == pc: return 0x1000
    st = max(1, min(0xffff, int(round(pc * 4096 * rate / PAULA_CLOCK))))
    return last if last and last != 0x1000 and abs(st - last) < 0.0017 * last else st


def plan(notes, clusters, ticks, table, bank):
    """per channel and tick: (period, volume, [(note, step, q) or None] x 2,
    samples) for the rings"""
    pcm = {k: np.frombuffer(bytes(bank[t['off']:t['off'] + t['len']]), np.int8).astype(np.int16)
           for k, t in table.items()}
    t5 = [5 * (latch(t[2]) + 1) for t in ticks]
    rings = [{} for _ in range(4)]
    cyc = np.zeros(len(ticks))
    clip = 0
    for c, cl in clusters:
        t0, t1 = cl[0].t0, max(n.t1 for n in cl)
        slots = [None, None]
        rem = wr = 0
        rows = []
        starts = {}
        for n in cl: starts.setdefault(n.t0, []).append(n)
        cur = [None, None]
        for t in range(t0, t1):
            for k in range(2):
                if cur[k] is not None and cur[k].t1 <= t: cur[k] = None
            for n in starts.get(t, ()):
                cur[n.slot] = n
                slots[n.slot] = Slot(n, table, pcm)
                n.ends = n.ends and n.t1 < t1
            pp = [m.per[t - m.t0] for m in cur if m is not None]
            pc = max(RING_MIN, min(pp))
            cnt, rem = divmod(rem + t5[t], pc)
            x = []
            for k in range(2):
                m = cur[k]
                if m is None:
                    x.append(None)
                    continue
                sl = slots[k]
                st = sl.step = ring_step(pc, m.per[t - m.t0], m.rate[t - m.t0], sl.step)
                if t == m.t0: sl.align(st, wr)
                x.append((m, st, m.w[t - m.t0], slots[k].run(st << 4, cnt)))
            wr += cnt
            s = sum(e[2] * e[3] for e in x if e is not None)
            need = max(64 * float(np.max(np.abs(s))) / 126.0 if cnt else 0, 64 * max(e[2] for e in x if e is not None))
            rows.append((t, pc, cnt, x, max(1, int(np.ceil(need)))))
        # the channel volume: as low as the peaks allow (all 8 bits in use),
        # but steady
        V = 0
        need = np.array([r[4] for r in rows])
        for i, (t, pc, cnt, x, nd) in enumerate(rows):
            if V < nd or V > 1.5 * need[i:i + 8].max():
                V = int(need[i:i + 16].max())
            on = [k for k in range(2) if x[k] is not None]
            lead = next((k for k in on if x[k][1] == 0x1000), None)
            y = None
            if lead is not None:
                # the lead voice at full scale (the CPU just copies it), if
                # the sum fits
                v = max(1, min(64, int(round(64 * x[lead][2]))))
                q = [None if e is None else int(round(32 * 64 * e[2] / v)) for e in x]
                q[lead] = 32
                if all(q[k] <= 32 for k in on):
                    y = sum(VT[q[k]][x[k][3] + 128] for k in on)
                    if cnt and not fits(y): y = None
            fast = y is not None
            if not fast: v = min(64, V)
            while not fast:
                q = [None if e is None else min(32, int(round(32 * 64 * e[2] / v))) for e in x]
                y = sum(VT[q[k]][x[k][3] + 128] for k in range(2) if x[k] is not None)
                if not cnt or fits(y): break
                if v < 64: v += 1; V = max(V, v)
                else:
                    f = 127.0 / np.max(np.abs(y)) * 0.99
                    clip += 1
                    x = [None if e is None else (e[0], e[1], e[2] * f, e[3]) for e in x]
            rings[c][t] = (pc, v, [None if e is None else (e[0], e[1], q[k]) for k, e in enumerate(x)], y.astype(np.int8), i == 0)
            # cycles per sample (mixasm.S)
            on.sort(key=lambda k: x[k][1] != 0x1000)
            cy = 0
            for i, k in enumerate(on):
                st = x[k][1] / 4096.0
                if st == 1: cy += 5 if fast and not i else 29 + 8 * i
                elif st < 1: cy += 23 + 22 * st + 4 * i
                else: cy += 49 + 8 * i
            cyc[t] += CONTENTION * (cnt * cy + 1500)
    return rings, cyc, clip


def sections(ticks, spec):
    """'0-3:4:60,20-38:2:40' -> per tick: voices the CPU may add, and the
    share of the CPU they may take (percent)"""
    cap = np.zeros(len(ticks), np.uint8)
    lim = np.zeros(len(ticks))
    part = [x.split(':') for x in spec.split(',') if x]
    part = [(*map(int, a.split('-')), int(b), float(c)) for a, b, c in part]
    o = 0
    for t, tk in enumerate(ticks):
        if tk[0]: o = tk[0][0]
        for a, b, c, d in part:
            if a <= o <= b: cap[t], lim[t] = c, d
    return cap, lim


def arrange(mod, ticks, table, bank, chmap, spec='', gain=0.5, worth=0.3, E=None):
    """notes and rings for the whole song"""
    import opt_alloc
    cap, lim = sections(ticks, spec)
    if E is None: E = opt_alloc.band_energies(mod, ticks, chmap)
    for i in range(6):
        out = opt_alloc.choose(mod, ticks, table, chmap, E.copy(), None, cap, worth)
        notes, clusters = place(notes_of(ticks, out, chmap, table, gain))
        rings, cyc, clip = plan(notes, clusters, ticks, table, bank)
        load = cyc / 1418.0
        over = np.nonzero((load > lim) & (cap > 0))[0]
        print('  CPU mixing: %.1f%% on average, at most %.1f%%; %d ticks over the limit, %d limited' %
              (load[cap > 0].mean() if cap.any() else 0, load.max(), len(over), clip))
        if not len(over): break
        extra = np.maximum((out == 1).sum(1) - 2, 0) + np.maximum((out == 2).sum(1) - 2, 0)
        for t in over:
            cap[t] = max(0, min(int(cap[t]), int(extra[t])) - 1)
    return notes, rings


def encode(notes, rings, ticks, table):
    """The stream, one record per tick:
         u8 ctl: 0x80 end of stream, 0x81 end of chunk, 0x40|n: n (1..63)
                 ticks without any change; otherwise
                 bit0 channel events, bit1 ring voice events, bit4 row
                 marker, bit5 tempo change
         [bit5] u16 CIA timer value
         [bit4] u8 order, u8 row, u8 plus
         [bit0] u8 mask of the channels (0-3), per channel: u8 flags:
             1 play a sample: u8 sample, u16 offset in words
             2 period, s8 difference       4 period, u16
             8 volume, u8 0..64           16 stop
            32 play the ring from here on
         [bit1] u8 mask of the ring voices (2 per channel), per voice:
             1 play a sample: u8 sample, u16 offset in words
             2 step, s8 difference         4 step, u16 (4.12)
             8 volume, u8 0..32           16 stop
    """
    import struct
    idx = {k: i for i, k in enumerate(sorted(table))}
    nt = len(ticks)
    ev = [{} for _ in range(nt + 1)]                 # tick -> voice id -> parts
    def put(t, i, flag, data=b''):
        e = ev[t].setdefault(i, [0, {}])
        e[0] |= flag
        e[1][flag] = data
    busy = [set() for _ in range(4)]                 # ticks a channel plays in
    for n in notes:
        if not n.ring: busy[n.ch].update(range(n.t0, n.t1))
    for c in range(4): busy[c].update(rings[c])
    chan = [{} for _ in range(4)]                    # tick -> (period, volume)
    for n in notes:
        if n.ring:
            i = 4 + 2 * n.ch + n.slot
            put(n.t0, i, 1, struct.pack('>BH', idx[n.smp], n.off // 2))
            if not n.ends and n.t1 in rings[n.ch] and not rings[n.ch][n.t1][4]:
                put(n.t1, i, 16)
        else:
            put(n.t0, n.ch, 1, struct.pack('>BH', idx[n.smp], n.off // 2))
            for k in range(n.t0, n.t1):
                chan[n.ch][k] = (n.per[k - n.t0], min(64, int(round(64 * n.w[k - n.t0]))))
            if not n.ends and n.t1 not in busy[n.ch]: put(n.t1, n.ch, 16)
    voice = [{} for _ in range(8)]
    for c in range(4):
        for t, (pc, v, sl, y, first) in rings[c].items():
            chan[c][t] = (pc, v)
            if first: put(t, c, 32)
            if t + 1 not in busy[c]: put(t + 1, c, 16)
            for k in range(2):
                if sl[k] is not None: voice[2 * c + k][t] = (sl[k][1], sl[k][2])
    for i, tab in enumerate(chan + voice):
        per = vol = None
        last = -1
        for t in sorted(tab):
            p, v = tab[t]
            if i < 4 and t != last + 1 and ev[last + 1].get(i, [0])[0] & 16:
                vol = None                           # (stop sets it to 0)
            last = t
            if p != per:
                if per is not None and -128 <= p - per <= 127: put(t, i, 2, struct.pack('>b', p - per))
                else: put(t, i, 4, struct.pack('>H', p))
                per = p
            if v != vol:
                put(t, i, 8, bytes([v]))
                vol = v
    for i in range(4):                               # a new note replaces the old one
        for e in ev:
            if i in e and e[i][0] & 33: e[i][0] &= ~16
    for i in range(4, 12):
        for e in ev:
            if i in e and e[i][0] & 1: e[i][0] &= ~16
    recs = []
    tempo = None
    for t in range(nt):
        mk, _, tp = ticks[t]
        ctl, body = 0, b''
        if tp != tempo:
            ctl |= 0x20
            body += struct.pack('>H', latch(tp))
            tempo = tp
        if mk is not None:
            ctl |= 0x10
            body += bytes(mk[:3])
        for bit, a, b in (1, 0, 4), (2, 4, 12):
            m, vb = 0, b''
            for i in range(a, b):
                if i in ev[t] and ev[t][i][0]:
                    f, d = ev[t][i]
                    m |= 1 << (i - a)
                    vb += bytes([f]) + b''.join(d[x] for x in (1, 2, 4, 8) if f & x)
            if m:
                ctl |= bit
                body += bytes([m]) + vb
        recs.append(bytes([ctl]) + body)
    out, i = [], 0
    while i < nt:
        n = 0
        while i + n < nt and n < 63 and recs[i + n] == b'\0': n += 1
        out.append(bytes([0x40 | n]) if n else recs[i])
        i += max(n, 1)
    return out


def render(notes, rings, ticks, table, bank, ns, rate):
    """what Paula plays, each side at 'rate' (ns[tick] samples per tick)"""
    pcm = {k: np.frombuffer(bytes(bank[t['off']:t['off'] + t['len']]), np.int8).astype(np.float32)
           for k, t in table.items()}
    at = np.concatenate([[0], np.cumsum(ns)])
    out = [np.zeros(at[-1], np.float32) for _ in range(2)]
    for c in range(4):
        o = out[0 if c in (0, 3) else 1]
        for t, (pc, v, sl, y, first) in rings[c].items():
            i = (np.arange(ns[t]) * (PAULA_CLOCK / rate / pc)).astype(np.int64)
            o[at[t]:at[t + 1]] += y[np.minimum(i, len(y) - 1)] * (v / 64.0)
    for n in notes:
        if n.ring: continue
        tb = table[n.smp]; a = pcm[n.smp]
        o = out[n.side - 1]
        pos = float(n.off)
        for i, p in enumerate(n.per):
            t = n.t0 + i
            x = pos + PAULA_CLOCK / rate / p * np.arange(ns[t] + 1)
            if tb['ll']:
                e = tb['lb'] + tb['ll']
                x = np.where(x >= e, tb['lb'] + (x - tb['lb']) % tb['ll'], x)
                y = a[np.minimum(x[:-1].astype(np.int64), len(a) - 1)]
            else:
                y = np.where(x[:-1] < len(a), a[np.minimum(x[:-1], len(a) - 1).astype(np.int64)], 0)
            pos = float(x[-1])
            o[at[t]:at[t + 1]] += y * (min(64, int(round(64 * n.w[i]))) / 64.0)
    return out
