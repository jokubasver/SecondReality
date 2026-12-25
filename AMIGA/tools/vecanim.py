"""
Vector animations: planar maps (planarmap.py) to a compact stream that the
Amiga plays with blitter lines and one blitter fill per frame.

  colours   the original's shades become up to 2^planes - 1 colours per frame
            (0 = nothing there); the palette follows the scene
  edges     an edge toggles the bitplanes in which the colours on its two
            sides differ; codes are chosen so that this is few planes
  points    are followed from frame to frame, only their changes are stored
"""
import random
import numpy as np


def off(c, a):
    """how wrong the 12 bit colour a looks for c: brightness, but the tint
    as well (plain rounding turns dark greys purple or green)"""
    r, g, b = (x * 17 - y for x, y in zip(a, c))
    return 4 * (0.3 * r + 0.59 * g + 0.11 * b) ** 2 + 2 * (r - g) ** 2 + (b - g) ** 2 + (r - b) ** 2


def amiga(c):
    lo = [min(14, int(v // 17)) for v in c]
    return min(((lo[0] + r, lo[1] + g, lo[2] + b) for r in (0, 1) for g in (0, 1) for b in (0, 1)),
               key=lambda a: off(c, a))


class Colours:
    """Which colour slot (1..n) each original shade uses, frame by frame:
    similar shades share a slot, mostly the one they had before.  vivid:
    more weight for red and yellow, which are small but stand out."""

    def __init__(self, maps, rgb, n, near=10.0, sticky=0.5, vivid=0.0):
        from scipy.optimize import linear_sum_assignment
        self.n = n
        self.assign, self.pal = [], []
        shown = [(0, 0, 0)] * (n + 1)
        of = {}                         # shade -> slot
        used = [self.areas(m) for m in maps]
        for t, ar in enumerate(used):
            # shades of the frames around count as well, so that slots are
            # not given away just before they are needed
            w = {}
            for k in range(-2, 5):
                if 0 <= t + k < len(used):
                    for c, a in used[t + k].items():
                        w[c] = w.get(c, 0) + a ** 0.7 * 0.7 ** abs(k) * (1 + vivid * (max(rgb[c]) - min(rgb[c]) if rgb[c][0] > rgb[c][2] else 0) / 64)
            cl = [([c], v, np.array(rgb[c], float)) for c, v in w.items()]
            while len(cl) > 1:
                best = None
                W = np.array([v for q, v, m in cl])
                M = np.array([m for q, v, m in cl])
                D = ((M[:, None] - M[None]) ** 2).sum(2)
                # shades that shared a slot before stay together more easily
                prev = np.array([of.get(q[0], -1 - i) for i, (q, v, m) in enumerate(cl)])
                D = D * np.where(prev[:, None] == prev[None], sticky, 1.0)
                cost = D * (W[:, None] * W[None] / (W[:, None] + W[None])) + np.eye(len(cl)) * 1e12
                if len(cl) <= n:
                    cost = np.where(D <= near * near, cost, 1e11)
                a, b = divmod(int(cost.argmin()), len(cl))
                if cost[a, b] >= 1e11:
                    break
                q = (cl[a][0] + cl[b][0], W[a] + W[b], (M[a] * W[a] + M[b] * W[b]) / (W[a] + W[b]))
                cl = [x for i, x in enumerate(cl) if i not in (a, b)] + [q]
            # clusters to slots: as many as possible keep theirs
            G = np.zeros((len(cl), n + 1))
            G[:, 0] = -1e9
            for i, (q, v, m) in enumerate(cl):
                for c in q:
                    if c in of:
                        G[i, of[c]] += w[c]
                for s in range(1, n + 1):
                    G[i, s] -= 1e-3 * abs(np.array(shown[s]) * 17 - m).max()
            r, c = linear_sum_assignment(-G)
            of = {z: int(s) for i, s in zip(r, c) for z in cl[i][0]}
            for s in set(of[c] for c in ar):
                m = [(rgb[c], ar[c]) for c in ar if of[c] == s]
                W = sum(a for _, a in m)
                m = [sum(p[k] * a for p, a in m) / W for k in range(3)]
                # changes once the mean is clearly off what is shown
                best = amiga(m)
                if off(m, shown[s]) > off(m, best) + 250:
                    shown[s] = best
            self.assign.append({c: of[c] for c in ar})
            self.pal.append(list(shown))

    @staticmethod
    def areas(m):
        ar = {}
        for c, a in m[0]:
            if c >= 0:
                ar[c] = ar.get(c, 0) + a
        return ar


def slot_edges(m, assign):
    """{((x, y), (x, y)): (slot, slot)} without edges inside one colour"""
    faces, ed = m[:2]
    sl = [assign.get(c, 0) if c >= 0 else 0 for c, a in faces]
    out = {}
    for k, (a, b) in ed.items():
        a = 0 if a is None else sl[a]
        b = 0 if b is None else sl[b]
        if a != b:
            out[k] = (min(a, b), max(a, b))
    return out


def choose_codes(all_edges, n, planes, rounds=60000, seed=1):
    """slot -> bit pattern, so that long edges change few planes"""
    W = np.zeros((n + 1, n + 1))
    for ed in all_edges:
        for ((x0, y0), (x1, y1)), (a, b) in ed.items():
            if y0 != y1 and (x0 or x1):
                v = 30 + max(abs(x0 - x1), abs(y0 - y1))
                W[a, b] += v
                W[b, a] += v
    size = 1 << planes
    ham = np.array([[bin(i ^ j).count('1') for j in range(size)] for i in range(size)])
    code = list(range(n + 1)) + list(range(n + 1, size))
    rnd = random.Random(seed)
    idx = np.arange(n + 1)
    T = float(W.sum()) / 200
    best, cur = None, float((W * ham[np.ix_(code[:n + 1], code[:n + 1])]).sum()) / 2
    for r in range(rounds):
        i, j = rnd.randrange(1, n + 1), rnd.randrange(1, size)
        if i == j:
            continue
        d = 0.0
        ci, cj = code[i], code[j]
        cc = np.array(code[:n + 1])
        others = (idx != i) & (idx != j)
        d += (W[i][others] * (ham[cj][cc[others]] - ham[ci][cc[others]])).sum()
        if j <= n:
            d += (W[j][others] * (ham[ci][cc[others]] - ham[cj][cc[others]])).sum()
        if d <= 0 or rnd.random() < np.exp(-d / max(T, 1e-9)):
            code[i], code[j] = cj, ci
            cur += d
            if best is None or cur < best[0]:
                best = (cur, list(code[:n + 1]))
        T *= 0.9999
    return best[1] if best else code[:n + 1]


def merge_straight(ed, known=(), tol=1.0, keep=0.35):
    """Removes points in the middle of (nearly) straight edges.  Points close
    to a known one (from the last frame) stay on smaller bends, so that
    points don't come and go all the time."""
    at = {}
    for (a, b), m in ed.items():
        at.setdefault(a, set()).add(b)
        at.setdefault(b, set()).add(a)
    get = lambda a, b: ed.get((a, b) if a < b else (b, a))
    grid = set()
    for x, y in known:
        x, y = int(round(x)), int(round(y))
        grid.update((x + i, y + j) for i in (-1, 0, 1) for j in (-1, 0, 1))

    def off(p):
        """distance from the line between its two neighbours, or None"""
        nb = at.get(p)
        if not nb or len(nb) != 2:
            return None
        a, b = nb
        if get(a, p) != get(p, b) or b in at[a]:
            return None
        dx, dy = b[0] - a[0], b[1] - a[1]
        L = (dx * dx + dy * dy) ** 0.5
        if L == 0 or (p[0] - a[0]) * dx + (p[1] - a[1]) * dy < 0 or (b[0] - p[0]) * dx + (b[1] - p[1]) * dy < 0:
            return None
        return abs(dx * (p[1] - a[1]) - dy * (p[0] - a[0])) / L
    while True:
        c = [(o + (0.5 if p in grid else 0), p) for p in at for o in [off(p)]
             if o is not None and o <= (keep if p in grid else tol)]
        if not c:
            return ed
        done = set()
        for o, p in sorted(c):
            nb = at[p]
            if p in done or nb & done:
                continue                # (its line may have changed: next round)
            a, b = nb
            if b in at[a]:
                continue
            m = get(a, p)
            for q in (a, b):
                del ed[(q, p) if q < p else (p, q)]
                at[q].discard(p)
            del at[p]
            ed[(a, b) if a < b else (b, a)] = m
            at[a].add(b)
            at[b].add(a)
            done |= {p, a, b}


def drawn(ed):
    """without the edges that need no line: horizontal, on the left border"""
    return {k: m for k, m in ed.items() if k[0][1] != k[1][1] and (k[0][0] or k[1][0])}


def same(a, b):
    """how sure two names (see planarmap) are the same point: 0 = not"""
    if a[0] & b[0]:
        return 3
    n = len(a[1] & b[1])
    return 0 if n < 2 or a[0] and b[0] else 2 if not a[0] and not b[0] else 1


def track(frames, limit=120):
    """frames: [({(p, q): mask}, names)] (before merge_straight) -> per frame
    ({slot: point}, {(slot, slot): mask}, [slots that ended]); a point keeps
    its slot for as long as it can be followed.  The new points of a frame
    take the lowest free slots, sorted by x."""
    out = []
    pos, vel, name = {}, {}, {}
    for ed, names in frames:
        # where the known points are now
        by = {}
        for p, (v, l) in names.items():
            for z in list(v) + list(l):
                by.setdefault(z, []).append(p)
        cand = []
        for s in pos:
            near = set(p for z in list(name[s][0]) + list(name[s][1]) for p in by.get(z, ()))
            for p in near:
                q = same(name[s], names[p])
                d = max(abs(p[0] - pos[s][0]), abs(p[1] - pos[s][1]))
                e = max(abs(p[0] - pos[s][0] - vel[s][0]), abs(p[1] - pos[s][1] - vel[s][1]))
                if q and d <= limit and (q == 3 or e <= 24):
                    cand.append((-q, e, s, p))
        cand.sort()
        ed = merge_straight(dict(ed), set(p for q, e, s, p in cand))
        left = set(p for k in ed for p in k)
        new = {}
        for q, e, s, p in cand:
            if s not in new and p in left:
                new[s] = p
                left.discard(p)
        # the others by their place
        nb, nbs = {}, {}
        for e, t in ((ed, nb), (out[-1][1] if out else (), nbs)):
            for a, b in e:
                t.setdefault(a, []).append(b)
                t.setdefault(b, []).append(a)
        for R in (2, 5):
            c = []
            for s in pos:
                if s in new:
                    continue
                m = [(new[q][0] - pos[q][0], new[q][1] - pos[q][1]) for q in nbs.get(s, []) if q in new]
                v = (sum(a for a, _ in m) / len(m), sum(b for _, b in m) / len(m)) if m else vel[s]
                x, y = pos[s][0] + v[0], pos[s][1] + v[1]
                for p in left:
                    d = max(abs(p[0] - x), abs(p[1] - y))
                    if d <= R and max(abs(p[0] - pos[s][0]), abs(p[1] - pos[s][1])) <= limit:
                        g = sum(1 for q in nbs.get(s, []) if q in new and new[q] in nb[p])
                        c.append((d - 1.5 * g, s, p))
            for d, s, p in sorted(c):
                if s not in new and p in left:
                    new[s] = p
                    left.discard(p)
        dead = [s for s in pos if s not in new]
        vel = {s: (new[s][0] - pos[s][0], new[s][1] - pos[s][1]) for s in new}
        k = 0
        for p in sorted(left):
            while k in new:             # (slots of points that just ended are free again)
                k += 1
            new[k] = p
            vel[k] = (0, 0)
        pos = new
        name = {s: names[p] for s, p in pos.items()}
        inv = {p: s for s, p in pos.items()}
        out.append((dict(pos), {tuple(sorted((inv[a], inv[b]))): m for (a, b), m in ed.items()}, dead))
    return out


def targets(T, k, w, h):
    """Where the points of key frame k are heading: their place in the next
    one, or straight on for those that end here."""
    pos, ed, dead = T[k]
    npos, ned, ndead = T[k + 1] if k + 1 < len(T) else (pos, ed, [])
    before = T[k - 1][0] if k else {}
    v = {}
    for s, p in pos.items():
        if s in npos and s not in ndead:
            v[s] = (npos[s][0] - p[0], npos[s][1] - p[1])
    nb = {}
    for a, b in ed:
        nb.setdefault(a, []).append(b)
        nb.setdefault(b, []).append(a)
    tgt = {}
    for s, p in pos.items():
        if s in v:
            tgt[s] = npos[s]
            continue
        if s in before and s not in dead:
            d = (p[0] - before[s][0], p[1] - before[s][1])
        else:
            m = [v[q] for q in nb.get(s, []) if q in v]
            d = tuple(int(round(sum(x[i] for x in m) / len(m))) for i in (0, 1)) if m else (0, 0)
        x, y = p[0] + d[0], p[1] + d[1]
        # what is on the border stays there
        x = p[0] if p[0] in (0, w) else min(w, max(0, x))
        y = p[1] if p[1] in (0, h) else min(h, max(0, y))
        tgt[s] = (x, y)
    return tgt


def needed(pos, tgt, a, b):
    """does the edge ever need a line?  (not if it is level or on the left border)"""
    return not ((pos[a][1] == pos[b][1] and tgt[a][1] == tgt[b][1]) or
                (pos[a][0] == pos[b][0] == tgt[a][0] == tgt[b][0] == 0))


def finish(T, w, h):
    """Adds the targets, drops edges that need no line and the points only
    they used, and gives the points their final slots.
    -> [(pos, target, edges, dead, open planes)]"""
    out = []
    keep = []
    for k in range(len(T)):
        pos, ed, dead = T[k]
        tgt = targets(T, k, w, h)
        e = {q: m for q, m in ed.items() if needed(pos, tgt, *q)}
        op = 0                          # planes filled up to the left border
        for q, m in ed.items():
            if q not in e and pos[q[0]][1] != pos[q[1]][1]:
                op |= m
        keep.append((pos, tgt, e, set(dead), op, set(s for q in e for s in q)))
    # a point lives from its first to its last use without a gap
    slot = {}                           # tracked slot -> final slot
    for k, (pos, tgt, e, dead, op, use) in enumerate(keep):
        ended = [s for s in slot if s in dead or s not in use]
        dd = sorted(slot[s] for s in ended)
        for s in ended:
            del slot[s]
        used = set(slot.values())
        n = 0
        for s in sorted((s for s in use if s not in slot), key=lambda s: pos[s]):
            while n in used:
                n += 1
            slot[s] = n
            used.add(n)
        # the player moves all points up to the last one in use: when there
        # are too many gaps, points from the end move there
        free = sorted(set(range(max(used, default=-1) + 1)) - used)
        if len(free) > 4 + len(used) // 16:
            by = {n: s for s, n in slot.items()}
            while free and free[0] < max(by):
                n = max(by)
                s = by.pop(n)
                dd = sorted(set(dd) | {n})
                slot[s] = free.pop(0)
                by[slot[s]] = s
                free = [f for f in free if f < max(by)]
        # screen points: the dot of an edge is the last pixel left of it
        f = lambda p: (max(p[0] - 1, 0), p[1])
        out.append(({slot[s]: f(pos[s]) for s in use}, {slot[s]: f(tgt[s]) for s in use},
                    {tuple(sorted((slot[a], slot[b]))): m for (a, b), m in e.items()}, dd, op))
    # the target of a point that lives on is its next place
    for k in range(len(out) - 1):
        npos, ndead = out[k + 1][0], out[k + 1][3]
        for s, p in out[k][1].items():
            assert s not in npos or s in ndead or npos[s] == p, (k, s, p, npos[s])
    return out


def rects(pos, tgt, ed, op, planes):
    """per plane: first word, words, first row, rows (0 = empty)"""
    r = []
    for p in range(planes):
        q = [z[s] for (a, b), m in ed.items() if m >> p & 1 for s in (a, b) for z in (pos, tgt)]
        if not q:
            assert not op >> p & 1
            r.append((0, 0, 0, 0))
            continue
        x0 = 0 if op >> p & 1 else min(x for x, y in q) >> 4
        x1 = max(x for x, y in q) >> 4
        y0, y1 = min(y for x, y in q), max(y for x, y in q)
        r.append((x0, x1 - x0 + 1, y0, y1 - y0))
    return r


def cost(f, planes):
    """blitter time of a picture (estimate, colour clocks)"""
    pos, tgt, ed, dead, op = f
    n = lines = px = 0
    for (a, b), m in ed.items():
        k = bin(m).count('1')
        lines += k
        px += k * max(abs(pos[a][0] - pos[b][0]), abs(pos[a][1] - pos[b][1]))
    return 5 * sum(r[1] * r[3] for r in rects(pos, tgt, ed, op, planes)) + 4 * px + 55 * lines + 50 * len(ed)


def pace(F, planes, budget, run=8):
    """per key frame the screen refreshes a picture may take on a plain
    A500, without changing all the time"""
    c = [cost(f, planes) for f in F]
    s = [1 if x < budget else 2 for x in c]
    i = 0
    while i < len(s):
        j = i
        while j < len(s) and s[j] == s[i]:
            j += 1
        if s[i] == 1 and j - i < run:
            s[i:j] = [2] * (j - i)
        i = j
    return s


def encode(F, pal, code, planes, step):
    """-> byte streams: palette, edges, points, moves; statistics.  See
    src/common/vecplay.c for the format."""
    S = [bytearray() for _ in range(4)]
    edges = []                          # in the player's order
    d = {}
    shown = [0] * len(pal[0])
    st = [0] * 4

    def way(v, q):
        a, b = v[0] - q[0], v[1] - q[1]
        if -8 <= a <= 7 and -8 <= b <= 7 and (a, b) != (-8, -8):
            st[0] += 1
            return bytes(((a & 15) << 4 | b & 15,))
        assert -128 <= v[0] <= 127 and -128 <= v[1] <= 127, v
        st[1] += 1
        return bytes((0x88, v[0] + 128, v[1] + 128))
    for k, (pos, tgt, ed, dead, op) in enumerate(F):
        c = [(code[s], c) for s, c in enumerate(pal[k]) if s and shown[s] != c]
        shown = list(pal[k])
        S[0].append(len(c) << 4 | step[k])
        for q, (r, g, b) in c:
            S[0] += bytes((q << 4 | r, g << 4 | b))
        for r in rects(pos, tgt, ed, op, planes):
            S[0] += bytes(r)
        gone = set(dead)
        # edges that end, from the back: the last one takes the place
        end = [i for i, (q, m) in enumerate(edges) if q[0] in gone or q[1] in gone or ed.get(q) != m]
        S[1] += bytes((255, len(end) - 255) if len(end) >= 255 else (len(end),))
        at = len(edges)
        for i in reversed(end):
            while at - i > 255:
                S[1].append(0)
                at -= 255
            S[1].append(at - i)
            at = i
            z = edges.pop()
            if i < len(edges):
                edges[i] = z
        # new edges by mask
        have = set(q for q, m in edges)
        add = sorted((m, q) for q, m in ed.items() if q not in have)
        i = 0
        while i < len(add):
            m = add[i][0]
            j = i
            while j < len(add) and add[j][0] == m and j - i < 15:
                j += 1
            S[1].append(m << 4 | (j - i))
            for _, q in add[i:j]:
                S[1] += bytes(q)
            i = j
        S[1].append(0)
        edges += [(q, m) for m, q in add]
        # new points
        n = max(pos, default=-1) + 1
        assert n <= 255 and len(edges) <= 511, (k, n, len(edges))
        new = sorted((s for s in pos if s in gone or s not in d), key=lambda s: (pos[s][0] > 255, s))
        hi = sum(pos[s][0] > 255 for s in new)
        S[2] += bytes((n, len(new) - hi, hi))
        v = {s: (tgt[s][0] - pos[s][0], tgt[s][1] - pos[s][1]) for s in pos}
        q = (0, 0)
        for s in new:
            S[2] += bytes((s, pos[s][0] & 255, pos[s][1])) + way(v[s], q)
            q = v[s]
        # the way to the next key frame; gaps count as well
        for s in range(n):
            S[3] += bytes((0,)) if s not in pos or s in new else way(v[s], d[s])
        d = v
    return S, st


def convert(frames, rgb, planes, w, h, area, thin, near, limit=250, budget=42000, vivid=0.0, pool=map, log=None):
    """frames: [polygons] of planarmap.load, one per key frame -> (F, colours
    per key frame, codes, streams)"""
    import planarmap
    ar = [area] * len(frames)
    maps = list(pool(planarmap.planar, [(q, w, h, a, thin) for q, a in zip(frames, ar)]))
    while True:
        C = Colours(maps, rgb, (1 << planes) - 1, near, vivid=vivid)
        E = [slot_edges(m, a) for m, a in zip(maps, C.assign)]
        code = choose_codes(E, (1 << planes) - 1, planes)
        T = track([({k: code[a] ^ code[b] for k, (a, b) in ed.items()}, m[2]) for ed, m in zip(E, maps)])
        F = finish(T, w, h)
        # too many points for the player: less detail in these frames
        bad = [k for k, f in enumerate(F) if len(f[0]) > limit]
        if log:
            log('%d key frames, %d with too many points' % (len(F), len(bad)))
        if not bad:
            break
        for k in bad:
            ar[k] *= 1.6
        for k, m in zip(bad, pool(planarmap.planar, [(frames[k], w, h, ar[k], thin) for k in bad])):
            maps[k] = m
    S, st = encode(F, C.pal, code, planes, pace(F, planes, budget))
    return F, C.pal, code, S


def build(name, tag, out, first, num, den, step, planes, fields, budget=42000, last=None, **kw):
    """Converts the flight of a VISU scene, writes <out>/<tag>_anim.h.
    vadump's frames are num/den animation frames apart, every step-th is a
    key frame, which lasts so many fields."""
    import hashlib, os, pickle, subprocess, sys
    from multiprocessing import Pool
    import planarmap, visu, gfxconv
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    src = [os.path.join(root, x) for x in ('tools/host/vadump.c', 'tools/host/xform.c', 'src/common/visu3d.c', 'src/common/visu3d.h')]
    h = hashlib.sha1(repr((name, first, num, den, step, planes, fields, budget, last, sorted(kw.items()))).encode())
    for f in src + [os.path.join(here, x) for x in ('planarmap.py', 'vecanim.py')] + [os.path.join(out, tag + '_scene.h')]:
        h.update(open(f, 'rb').read())
    cache = os.path.join(out, tag + '_anim.' + h.hexdigest()[:12])
    if not os.path.exists(cache):
        exe = os.path.join(out, 'vadump_' + name)
        subprocess.run(['gcc', '-w', '-O2', '-DSCENE_' + name, '-I' + os.path.join(here, 'host'), '-I' + os.path.join(root, 'src/common'),
                        '-I' + out] + src[:2] + ['-o', exe], check=True)
        raw = os.path.join(out, tag + '_polys.bin')
        with open(raw, 'wb') as f:
            subprocess.run([exe, str(first), str(num), str(den), '9999'], stdout=f, check=True)
        fr = [q for t, q in planarmap.load(raw)][::step]
        if last:
            fr = fr[:last]
        rgb = [tuple(min(255, v * 4) for v in c) for c in visu.Scene(os.path.join(root, '../MAIN/DATA', name)).palette]
        with Pool() as p:
            r = convert(fr, rgb, planes, 320, 150, budget=budget, pool=lambda f, a: p.map(f, a, chunksize=4), log=print, **kw)
        for f in os.listdir(out):
            if f.startswith(tag + '_anim.') and not f.endswith('.h'):
                os.remove(os.path.join(out, f))
        pickle.dump(r, open(cache, 'wb'))
    F, pal, code, S = pickle.load(open(cache, 'rb'))
    H = gfxconv.Header(tag + '_anim.h')
    for n, d in zip(('pal', 'edges', 'pts', 'moves'), S):
        H.array('%s_%s' % (tag, n), bytes(d))
    H.define('%s_KEYS' % tag.upper(), len(F))
    H.define('%s_FIELDS' % tag.upper(), fields)
    H.write(out)
    return F, pal, code, S
