"""
Vector animations: planar maps (planarmap.py) to a compact stream that the
Amiga plays with blitter lines and one blitter fill per frame.

  colours   the original's shades become up to 2^planes - 1 colours per frame
            (0 = black, nothing there), which change as little as possible
  edges     an edge toggles the bitplanes in which the colours on its two
            sides differ; codes are chosen so that this is few planes
  points    are followed from key frame to key frame, only their changes are
            stored; key frames are where straight lines between them do not do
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
    """Which colour each original shade is shown in, key frame by key frame:
    at most n (and black) at a time, close to the original's, and above all
    the same from one key frame to the next, for every polygon.
    areas: per key frame {shade: pixels}; moves: per key frame {(shade, shade
    in the next one): pixels} of the polygons that are in both."""

    def __init__(self, areas, moves, rgb, n, keep=0.6, power=0.75, vivid=0.0, rounds=8):
        from scipy.optimize import linear_sum_assignment
        import itertools
        C = np.array(rgb, float)
        lv = np.arange(16) * 17.0
        self.show = [None] * len(areas)

        def wrong(d):
            r, g, b = d[..., 0], d[..., 1], d[..., 2]
            return 4 * (0.3 * r + 0.59 * g + 0.11 * b) ** 2 + 2 * (r - g) ** 2 + (b - g) ** 2 + (r - b) ** 2

        def change(d):
            """a shade that moves without a reason: any change is seen"""
            w = wrong(d)
            return w + 150 * (w > 60)
        corner = {}
        for c in set(c for a in areas for c in a):
            q = [sorted(set((min(15, int(v // 17)), min(15, int(v // 17) + 1)))) for v in rgb[c]]
            corner[c] = [k for k in itertools.product(*q)]
        W = [{c: a ** power * (1 + vivid * (max(rgb[c]) - min(rgb[c]) if rgb[c][0] > rgb[c][2] else 0) / 64)
              for c, a in q.items()} for q in areas]

        def solve(t, nxt):
            sh = sorted(areas[t])
            if not sh:
                return {}
            cand = set(k for c in sh for k in corner[c])
            for u in (t - 1, t + 1):
                if 0 <= u < len(areas) and self.show[u]:
                    cand |= set(self.show[u].values())
            # means of near shades, for those that must share
            for c in sh:
                for d in sh:
                    if c < d and np.abs(C[c] - C[d]).max() < 60:
                        w = W[t][c] / (W[t][c] + W[t][d])
                        cand.add(amiga(C[c] * w + C[d] * (1 - w)))
            cand.discard((0, 0, 0))
            cand = [(0, 0, 0)] + sorted(cand)
            K = np.array(cand) * 17.0
            S = C[sh]
            cost = wrong(K[None] - S[:, None]) * np.array([W[t][c] for c in sh])[:, None]
            at = {c: i for i, c in enumerate(sh)}
            if t and self.show[t - 1]:
                for (c, d), a in moves[t - 1].items():
                    if d in at and c in self.show[t - 1]:
                        was = np.array(self.show[t - 1][c]) * 17.0
                        cost[at[d]] += keep * a ** power * change((K - was) - (C[d] - C[c]))
            if nxt and t + 1 < len(areas) and self.show[t + 1]:
                for (c, d), a in moves[t].items():
                    if c in at and d in self.show[t + 1]:
                        will = np.array(self.show[t + 1][d]) * 17.0
                        cost[at[c]] += keep * a ** power * change((will - K) - (C[d] - C[c]))
            # n of the candidates: one more at a time, then exchanges
            sel = [0]
            cur = cost[:, 0].copy()
            while len(sel) <= n:
                gain = np.maximum(0, cur[:, None] - cost).sum(0)
                k = int(gain.argmax())
                if gain[k] <= 1e-9:
                    break
                sel.append(k)
                cur = np.minimum(cur, cost[:, k])
            for _ in range(30):
                best = None
                q = cost[:, sel]
                o = np.sort(q, 1)
                first = q.argmin(1)
                second = o[:, 1] if len(sel) > 1 else o[:, 0] + 1e9
                now = o[:, 0]
                for j in range(1, len(sel)):
                    base = np.where(first == j, second, now)
                    tot = np.minimum(base[:, None], cost).sum(0)
                    k = int(tot.argmin())
                    if tot[k] < now.sum() - 1e-6 and (best is None or tot[k] < best[0]):
                        best = (tot[k], j, k)
                if not best:
                    break
                sel[best[1]] = best[2]
            pick = np.array(sel)[cost[:, sel].argmin(1)]
            return {c: cand[pick[i]] for i, c in enumerate(sh)}
        for t in range(len(areas)):
            self.show[t] = solve(t, False)
        for r in range(rounds):
            changed = 0
            for t in (range(len(areas) - 1, -1, -1) if r % 2 == 0 else range(len(areas))):
                q = solve(t, True)
                changed += q != self.show[t]
                self.show[t] = q
            if not changed:
                break
        # colours to slots: they stay, or follow the polygons
        self.n = n
        self.assign, self.pal = [], []
        of, shown = {}, [(0, 0, 0)] * (n + 1)
        for t, sh in enumerate(self.show):
            cols = sorted(set(sh.values()) - {(0, 0, 0)})
            G = np.zeros((len(cols), n + 1))
            G[:, 0] = -1e9
            at = {c: i for i, c in enumerate(cols)}
            for s in range(1, n + 1):
                if shown[s] in at:
                    G[at[shown[s]], s] += 0.5
            if t:
                for (c, d), a in moves[t - 1].items():
                    if d in sh and sh[d] in at and self.assign[t - 1].get(c, 0):
                        G[at[sh[d]], self.assign[t - 1][c]] += a
            r, q = linear_sum_assignment(-G)
            slot = {(0, 0, 0): 0}
            for i, s in zip(r, q):
                slot[cols[i]] = int(s)
                shown[int(s)] = cols[i]
            self.assign.append({c: slot[k] for c, k in sh.items()})
            self.pal.append(list(shown))


def areas_moves(frames, w, h):
    """frames: polygons as from planarmap.load -> for Colours: what is seen of
    each shade and how the shades of polygons go on in the next frame"""
    from PIL import Image, ImageDraw
    seen = []
    for q in frames:
        im = Image.new('I', (w, h), 0)
        d = ImageDraw.Draw(im)
        for i, (c, p, ids) in enumerate(q):
            if len(p) > 2:
                d.polygon([tuple(v) for v in p], fill=i + 1)
        n = np.bincount(np.asarray(im).ravel(), minlength=len(q) + 1)
        o = {}
        for i, (c, p, ids) in enumerate(q):
            if n[i + 1]:
                k = (ids[0][0], frozenset(z for v in ids for z in v[1:] if z >= 0))
                a = o.get(k, (c, 0))
                o[k] = (c, a[1] + int(n[i + 1]))
        seen.append(o)
    areas, moves = [], []
    for t, o in enumerate(seen):
        a = {}
        for c, n in o.values():
            a[c] = a.get(c, 0) + n
        areas.append(a)
        m = {}
        if t + 1 < len(seen):
            for k, (c, n) in o.items():
                if k in seen[t + 1]:
                    d, n2 = seen[t + 1][k]
                    m[(c, d)] = m.get((c, d), 0) + min(n, n2)
        moves.append(m)
    return areas, moves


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
        return 4
    n = len(a[1] & b[1])
    if n < 2:
        # the visible end of the same edge, now behind something else
        return 1 if n and not (a[0] and b[0]) and max(a[1] & b[1])[0] >= 0 else 0
    return 0 if a[0] and b[0] else 3 if not a[0] and not b[0] else 2


def track(frames, limit=120, time=None):
    """frames: [({(p, q): mask}, names)] (before merge_straight) -> per frame
    ({slot: point}, {(slot, slot): mask}, [slots that ended]); a point keeps
    its slot for as long as it can be followed.  The new points of a frame
    take the lowest free slots, sorted by x.  time: when the frames are."""
    out = []
    pos, vel, name = {}, {}, {}
    for num, (ed, names) in enumerate(frames):
        dt = time[num] - time[num - 1] if time and num else 1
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
                e = max(abs(p[0] - pos[s][0] - vel[s][0] * dt), abs(p[1] - pos[s][1] - vel[s][1] * dt))
                if q > 1 and d <= limit and (q == 4 or e <= 24):
                    cand.append((-q, e, s, p))
                elif q == 1 and e <= 24:
                    cand.append((-q, e, s, p))
        cand.sort()
        ed = merge_straight(dict(ed), set(p for q, e, s, p in cand if q < -1))
        left = set(p for k in ed for p in k)
        # which way their edges go
        nb, nbs = {}, {}
        for e, t in ((ed, nb), (out[-1][1] if out else (), nbs)):
            for a, b in e:
                t.setdefault(a, []).append(b)
                t.setdefault(b, []).append(a)
        new = {}
        for q, e, s, p in cand:
            if s in new or p not in left:
                continue
            if q == -1:
                # the edge must go on in the same direction from here
                m = max(name[s][1] & names[p][1])
                r = [o for o in nbs.get(s, ()) if m in name[o][1]]
                t = [o for o in nb[p] if m in names[o][1]]
                if len(r) != 1 or len(t) != 1:
                    continue
                a = (pos[r[0]][0] - pos[s][0], pos[r[0]][1] - pos[s][1])
                b = (t[0][0] - p[0], t[0][1] - p[1])
                if a[0] * b[0] + a[1] * b[1] <= 0:
                    continue
            new[s] = p
            left.discard(p)
        # the others by their place
        for R in (2, 5):
            c = []
            for s in pos:
                if s in new:
                    continue
                m = [(new[q][0] - pos[q][0], new[q][1] - pos[q][1]) for q in nbs.get(s, []) if q in new]
                v = (sum(a for a, _ in m) / len(m), sum(b for _, b in m) / len(m)) if m else (vel[s][0] * dt, vel[s][1] * dt)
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
        vel = {s: ((new[s][0] - pos[s][0]) / dt, (new[s][1] - pos[s][1]) / dt) for s in new}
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


def shade_edges(m):
    """like slot_edges, for the shades themselves (XOR of both sides)"""
    f = [max(0, c) for c, a in m[0]]
    out = {}
    for k, (a, b) in m[1].items():
        x = (0 if a is None else f[a]) ^ (0 if b is None else f[b])
        if x:
            out[k] = x
    return out


def draw_shades(polys, w, h):
    from PIL import Image, ImageDraw
    im = Image.fromarray(np.zeros((h, w), np.uint8))
    d = ImageDraw.Draw(im)
    for c, p, ids in polys:
        if len(p) > 2:
            d.polygon([tuple(q) for q in p], fill=int(c))
    return np.asarray(im)


def draw_moved(pos, tgt, ed, part, w, h):
    """what the player shows: the points part of their way on, one dot per
    row of an edge, filled from the right"""
    b = np.zeros((h + 1, w), np.uint8)
    P = {q: (int(max(0, p[0] - 1) + (tgt[q][0] - p[0]) * part + .5), int(p[1] + (tgt[q][1] - p[1]) * part + .5))
         for q, p in pos.items()}
    for (i, j), m in ed.items():
        (x0, y0), (x1, y1) = P[i], P[j]
        if y0 == y1 or (x0 <= 0 and x1 <= 0):
            continue
        if y0 > y1:
            x0, y0, x1, y1 = x1, y1, x0, y0
        dy, dx, a = y1 - y0, x1 - x0, abs(x1 - x0)
        r = np.arange(dy)
        k = (2 * a * r + dy) // (2 * dy) if dy > a else -((-r * a) // dy)
        np.bitwise_xor.at(b, (y0 + r, np.clip(x0 + (k if dx >= 0 else -k), 0, w - 1)), m)
    return np.bitwise_xor.accumulate(b[:h, ::-1], axis=1)[:, ::-1]


DURATIONS = (1, 2, 3, 4, 5, 6, 8)          # fields from one key frame to the next
_plan = {}


def bad(e):
    """how bad e % wrong pixels are in one field: rather everywhere a few"""
    return e + e * e / 6


def _stretches(a):
    """how wrong the picture is in the stretches that start at a"""
    frames, maps, ed, rgb, w, h = (_plan[k] for k in ('frames', 'maps', 'ed', 'rgb', 'w', 'h'))
    out = []
    for D in DURATIONS:
        if a + D >= len(frames):
            out.append(1e12)
            continue
        T = track([(ed[a], maps[a][2]), (ed[a + D], maps[a + D][2])], time=[a, a + D])
        tgt = targets(T, 0, w, h)
        e = 0
        for j in range(D):
            d = np.abs(rgb[draw_moved(T[0][0], tgt, T[0][1], j / D, w, h)] - rgb[draw_shades(frames[a + j], w, h)]).max(2)
            e += bad(np.minimum(1, d / 48).mean() * 100)
        out.append(e)
    return out


def plan(frames, maps, rgb, w, h, price):
    """The key frames (field numbers) that make the picture least wrong, when
    each of them costs price (see bad)"""
    from multiprocessing import Pool
    _plan.update(frames=frames, maps=maps, ed=[shade_edges(m) for m in maps], w=w, h=h,
                 rgb=np.array(rgb, int))
    with Pool() as p:                   # (has a copy of _plan)
        cost = np.array(p.map(_stretches, range(len(frames)), chunksize=16))
    n = len(frames) - 1
    best, prev = [0] + [1e18] * n, [0] * (n + 1)
    for a in range(n):
        for D, c in zip(DURATIONS, cost[a]):
            if a + D <= n and best[a] + c + price < best[a + D]:
                best[a + D], prev[a + D] = best[a] + c + price, a
    k = [n]
    while k[-1]:
        k.append(prev[k[-1]])
    k.reverse()
    print('%d fields, %d key frames, badness %.2f' % (n + 1, len(k), (best[n] - price * (len(k) - 1)) / n))
    return k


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


def encode(F, pal, code, planes, step, time):
    """-> byte streams: palette, edges, points, moves; statistics.  See
    src/common/vecplay.c for the format."""
    S = [bytearray() for _ in range(4)]
    edges = []                          # in the player's order
    d = {}
    shown = [0] * len(pal[0])
    st = [0] * 4
    before = 0                          # how long the last key frame lasted

    def way(v, q, anew=False):
        a, b = v[0] - q[0], v[1] - q[1]
        if not (anew and (a, b) == (0, 0) and v != (0, 0)) and -8 <= a <= 7 and -8 <= b <= 7 and (a, b) != (-8, -8):
            st[0] += 1
            return bytes(((a & 15) << 4 | b & 15,))
        assert -128 <= v[0] <= 127 and -128 <= v[1] <= 127, v
        st[1] += 1
        return bytes((0x88, v[0] + 128, v[1] + 128))
    for k, (pos, tgt, ed, dead, op) in enumerate(F):
        c = [(code[s], c) for s, c in enumerate(pal[k]) if s and shown[s] != c]
        shown = list(pal[k])
        dur = time[k + 1] - time[k] if k + 1 < len(F) else 1
        assert dur <= 8 and step[k] <= 2
        S[0].append(len(c) << 4 | (dur - 1) << 1 | step[k] - 1)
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
        # the way to the next key frame; gaps count as well.  0 leaves the
        # speed as it was: not when the time to go the same way is another
        for s in range(n):
            S[3] += bytes((0,)) if s not in pos or s in new else way(v[s], d[s], dur != before)
        d, before = v, dur
    return S, st


def convert(frames, rgb, planes, w, h, area, thin, time, limit=250, budget=42000, vivid=0.0, pool=map, log=None, maps=None):
    """frames: [polygons] of planarmap.load, one per key frame, time: their
    fields -> (F, colours per key frame, codes, streams, time)"""
    import planarmap
    ar = [area] * len(frames)
    if maps is None:
        maps = list(pool(planarmap.planar, [(q, w, h, a, thin) for q, a in zip(frames, ar)]))
    seen, moves = areas_moves(frames, w, h)
    C = Colours(seen, moves, rgb, (1 << planes) - 1, vivid=vivid)
    while True:
        E = [slot_edges(m, a) for m, a in zip(maps, C.assign)]
        code = choose_codes(E, (1 << planes) - 1, planes)
        T = track([({k: code[a] ^ code[b] for k, (a, b) in ed.items()}, m[2]) for ed, m in zip(E, maps)], time=time)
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
    S, st = encode(F, C.pal, code, planes, pace(F, planes, budget), time)
    return F, C.pal, code, S, time


def build(name, tag, out, first, num, den, planes, every=None, price=None, budget=42000, last=None, area=1, thin=0.25, **kw):
    """Converts the flight of a VISU scene, writes <out>/<tag>_anim.h.
    A field is num/den animation frames; there is a key frame every so many
    fields, or where it is worth its price (see plan)."""
    import hashlib, os, pickle, subprocess, sys
    from multiprocessing import Pool
    import planarmap, visu, gfxconv
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    src = [os.path.join(root, x) for x in ('tools/host/vadump.c', 'tools/host/xform.c', 'src/common/visu3d.c', 'src/common/visu3d.h')]
    h = hashlib.sha1(repr((name, first, num, den, planes, every, price, budget, last, area, thin, sorted(kw.items()))).encode())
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
        fr = [q for t, q in planarmap.load(raw)][:last]
        rgb = [tuple(min(255, v * 4) for v in c) for c in visu.Scene(os.path.join(root, '../MAIN/DATA', name)).palette]
        with Pool() as p:
            pool = lambda f, a: p.map(f, a, chunksize=4)
            maps = None
            if every:
                time = list(range(0, len(fr), every))
            else:
                maps = pool(planarmap.planar, [(q, 320, 150, area, thin) for q in fr])
                time = plan(fr, maps, rgb, 320, 150, price)
                maps = [maps[t] for t in time]
            r = convert([fr[t] for t in time], rgb, planes, 320, 150, area, thin, time, budget=budget, pool=pool, log=print, maps=maps, **kw)
        for f in os.listdir(out):
            if f.startswith(tag + '_anim.') and not f.endswith('.h'):
                os.remove(os.path.join(out, f))
        pickle.dump(r, open(cache, 'wb'))
    F, pal, code, S, time = pickle.load(open(cache, 'rb'))
    H = gfxconv.Header(tag + '_anim.h')
    for n, d in zip(('pal', 'edges', 'pts', 'moves'), S):
        H.array('%s_%s' % (tag, n), bytes(d))
    H.define('%s_KEYS' % tag.upper(), len(F))
    H.define('%s_DURATIONS' % tag.upper(), sum(1 << d for d in set(b - a - 1 for a, b in zip(time, time[1:]))))
    H.write(out)
    return F, pal, code, S, time
