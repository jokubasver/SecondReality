"""
Vector animations: the outlines of every picture (planarmap.py) as a compact
stream, which the Amiga plays with blitter lines and one blitter fill per
picture (src/common/vecplay.c).

  faces     small ones join a neighbour, without coming and going
  colours   a polygon keeps its colour register for as long as it is seen;
            the register's colour follows the true one
  codes     which number a register has decides how many planes an edge is
            drawn in and how much of a plane is filled (veccode.c)
  points    are followed from picture to picture
  times     a picture every so many screen refreshes, as a plain A500 can do
  bits      Huffman codes for all that changes
"""
import collections
import heapq
import numpy as np

W, H = 320, 150


def off(c, a):
    """how wrong the 12 bit colour a looks for c: brightness, but the tint
    as well (plain rounding turns dark greys purple or green)"""
    r, g, b = (x * 17 - y for x, y in zip(a, c))
    return 4 * (0.3 * r + 0.59 * g + 0.11 * b) ** 2 + 2 * (r - g) ** 2 + (b - g) ** 2 + (r - b) ** 2


def amiga(c):
    lo = [min(14, int(v // 17)) for v in c]
    return min(((lo[0] + r, lo[1] + g, lo[2] + b) for r in (0, 1) for g in (0, 1) for b in (0, 1)),
               key=lambda a: off(c, a))


class Tracks:
    """Which polygons share a colour register.  A track is one register for as
    long as the same polygons use it; at most n at a time.
    area: per picture {polygon: pixels}; colour(polygon, picture): rgb;
    beside: per picture {polygon: polygons it touches}
    of: per picture {polygon: track}; span: first, last picture of a track;
    true: its colours."""

    def __init__(self, area, colour, n, beside, tol=9.0, split=13.0, wide=1.0, small=300, look=12):
        T = len(area)
        self.of, self.span, self.true = [], [], {}
        members = {}
        light = np.array([.3, .59, .11])

        def dist(a, b):
            d = a - b
            return float((light @ d) ** 2 * 3 + (d * d).mean()) ** .5 / 2

        def mean(ms, u):
            w = c = 0
            for m in ms:
                if m in area[u]:
                    a = area[u][m] + 1
                    w += a
                    c = c + a * colour(m, u)
            return c / w if w else None

        def apart(k, ms, t):
            """how different polygon k gets from the track in the next pictures"""
            r = 0
            for u in range(t, min(T, t + look), 3):
                if k in area[u]:
                    m = mean(ms, u)
                    if m is not None:
                        r = max(r, dist(colour(k, u), m))
            return r

        def more(px):
            """small ones may differ more"""
            return min(wide, max(1.0, (small / (px + 1.0)) ** .5))

        def new(t):
            self.span.append([t, t])
            members[len(self.span) - 1] = set()
            return len(self.span) - 1
        for t in range(T):
            vis = area[t]
            for s in list(members):
                members[s] &= set(vis)
                if not members[s]:
                    del members[s]
            of = {k: s for s, ms in members.items() for k in ms}
            # those that no longer fit leave, with all that look the same
            for s in list(members):
                if len(members[s]) > 1:
                    m = mean(members[s], t)
                    for k in sorted(members[s], key=lambda k: (vis[k], k[0], sorted(k[1]))):
                        if k in members[s] and len(members[s]) > 1 and dist(colour(k, t), m) > split * more(vis[k]):
                            g = [q for q in members[s] if dist(colour(q, t), colour(k, t)) < 2]
                            if len(g) == len(members[s]):
                                break
                            for q in g:
                                members[s].discard(q)
                                del of[q]
                            m = mean(members[s], t)
            for k in sorted((k for k in vis if k not in of), key=lambda k: (-vis[k], k[0], sorted(k[1]))):
                b = sorted((apart(k, ms, t), s) for s, ms in members.items())
                f = more(vis[k])
                nb = [s for d, s in b if f > 1 and d <= tol * f and
                      any(q[0] == k[0] and q in members[s] for q in beside[t].get(k, ()))]
                if nb:
                    s = nb[0]
                elif b and b[0][0] <= tol:
                    s = b[0][1]
                elif len(members) < n:
                    s = new(t)
                else:
                    # none left: the two most alike share one, or this one joins
                    best = (b[0][0] * min(vis[k], 400) ** .5, None)
                    ss = list(members)
                    ms = {s: mean(members[s], t) for s in ss}
                    ar = {s: sum(vis[m] for m in members[s]) for s in ss}
                    for i in range(len(ss)):
                        for j in range(i):
                            d = dist(ms[ss[i]], ms[ss[j]]) * min(ar[ss[i]], ar[ss[j]], 400) ** .5 * 1.5
                            if d < best[0]:
                                best = (d, (ss[i], ss[j]) if ar[ss[i]] < ar[ss[j]] else (ss[j], ss[i]))
                    if best[1] is None:
                        s = b[0][1]
                    else:
                        i, j = best[1]
                        members[j] |= members[i]
                        for q in members[i]:
                            of[q] = j
                        del members[i]
                        s = new(t)
                members[s].add(k)
                of[k] = s
            for s, ms in members.items():
                self.span[s][1] = t
                self.true.setdefault(s, []).append(mean(ms, t))
            self.of.append(dict(of))


def settle(C, area, colour, n, hold=None, still=15.0, step=30.0, sweeps=25, cap=400, tries=16):
    """Tracks once more, over the whole flight: which of the n registers each
    polygon has in each picture.  Tracks decides picture by picture, so where
    there are more colours than registers, polygons change their looks when
    others come.  Here each polygon in turn takes the cheapest way through the
    registers, until none wants another one: errors in colour (squares, CIELAB,
    by area) and, still times as much, changes of the error; step: a change of
    register.  hold: how long each picture is shown.  Where this ends depends
    on whose turn it is: the best of some tries."""
    T = len(area)
    if hold is None:
        hold = np.ones(T)
    reg, free = {}, [-1] * n
    for s in sorted(C.true, key=lambda s: C.span[s]):
        a, b = C.span[s]
        r = min((r for r in range(n) if free[r] < a), key=lambda r: free[r])
        reg[s], free[r] = r, b
    seen = collections.defaultdict(list)
    for t in range(T):
        for k in area[t]:
            seen[k].append(t)
    runs, way = [], []                  # polygon, first picture, colours, weights
    W, S = np.zeros((T, n)), np.zeros((T, n, 3))
    for k, ts in seen.items():
        for u in np.split(ts, np.nonzero(np.diff(ts) != 1)[0] + 1):
            L = lab(np.array([colour(k, t) for t in u])) * np.array([3 ** .5, 1, 1])
            w = np.array([min(area[t][k] + 1, cap) * hold[t] for t in u], float)
            r = np.array([reg[C.of[t][k]] for t in u])
            runs.append((k, u, L, w))
            way.append(r)
            W[u, r] += w
            S[u, r] += w[:, None] * L
    first, best = (way, W, S), None
    for seed in range(tries):
        rng = np.random.default_rng(seed)
        way, W, S = list(first[0]), first[1].copy(), first[2].copy()
        for _ in range(sweeps):
            changed = 0
            for i in rng.permutation(len(runs)):
                k, u, L, w = runs[i]
                r = way[i]
                W[u, r] -= w
                S[u, r] -= w[:, None] * L
                W[u] = np.where(W[u] < 1e-6, 0, W[u])
                w1 = w[:, None]
                # how wrong its colour is in each register, and what joining costs all
                e = (S[u] + (w1 * L)[:, None]) / (W[u] + w1)[..., None] - L[:, None]
                m = np.where(W[u][..., None] > 0, S[u] / np.maximum(W[u], 1e-9)[..., None], L[:, None])
                c = w1 * W[u] / (w1 + W[u]) * ((L[:, None] - m) ** 2).sum(2)
                sums, back = c[0].copy(), []
                for j in range(1, len(u)):
                    a = min(w[j], w[j - 1])
                    q = sums[:, None] + ((e[j][None] - e[j - 1][:, None]) ** 2).sum(2) * a * still + step * a * (1 - np.eye(n))
                    b = q.argmin(0)
                    back.append(b)
                    sums = q[b, np.arange(n)] + c[j]
                o = [int(sums.argmin())]
                for b in reversed(back):
                    o.append(int(b[o[-1]]))
                new = np.array(o[::-1])
                changed += (new != r).any()
                way[i] = new
                W[u, new] += w
                S[u, new] += w[:, None] * L
            if not changed:
                break
        # what it comes to
        cost = 0
        for (k, u, L, w), r in zip(runs, way):
            e = S[u, r] / W[u, r][:, None] - L
            a = np.minimum(w[1:], w[:-1])
            cost += (w * (e ** 2).sum(1)).sum() + (a * still * (np.diff(e, axis=0) ** 2).sum(1)).sum() + step * a[r[1:] != r[:-1]].sum()
        if best is None or cost < best[0]:
            best = cost, way
    way = best[1]
    # a track: a register for as long as a polygon stays in it
    of = [{} for _ in range(T)]
    for (k, u, L, w), r in zip(runs, way):
        for t, q in zip(u, r):
            of[t][k] = int(q)
    C.of, C.span, C.true = [{} for _ in range(T)], [], {}
    for r in range(n):
        last = set()
        for t in range(T):
            m = [k for k in area[t] if of[t][k] == r]
            if m:
                if not last & set(m):
                    s = len(C.span)
                    C.span.append([t, t])
                    C.true[s] = []
                C.span[s][1] = t
                w = np.array([area[t][k] + 1 for k in m], float)
                C.true[s].append((w[:, None] * np.array([colour(k, t) for k in m])).sum(0) / w.sum())
                for k in m:
                    C.of[t][k] = s
            last = set(m)


def lab(c):
    """colours (0..255) as the eye measures them (CIELAB)"""
    c = np.asarray(c, float) / 255
    c = np.where(c > .04045, ((c + .055) / 1.055) ** 2.4, c / 12.92)
    x = c @ np.array([[.4124, .2126, .0193], [.3576, .7152, .1192], [.1805, .0722, .9505]]) / np.array([.9505, 1, 1.089])
    f = np.where(x > .008856, np.cbrt(x), 7.787 * x + 16 / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def steady(path, change=100.0, light=2.0, hue=8.0, lift=1.5):
    """The 12 bit colours of a track: close to the true ones (brightness above
    all, then the tint), with few changes, no two steps at once (lift), and
    rather in steps of brightness than from one tint to another (hue)"""
    c = set()
    for p in path:
        lo = [min(14, int(v // 17)) for v in p]
        c |= set((lo[0] + r, lo[1] + g, lo[2] + b) for r in (0, 1) for g in (0, 1) for b in (0, 1))
    c = sorted(c)
    K, L = lab(np.array(c) * 17.0), lab(path)
    e = ((K[None] - L[:, None]) ** 2 * np.array([light, 1, 1])).sum(2)
    M = change * (1 - np.eye(len(c))) + ((K[None] - K[:, None]) ** 2 * np.array([lift, hue, hue])).sum(2)
    cost, back = e[0].copy(), []
    for t in range(1, len(L)):
        q = cost[:, None] + M
        w = q.argmin(0)
        back.append(w)
        cost = q[w, np.arange(len(c))] + e[t]
    k = int(cost.argmin())
    o = [k]
    for w in reversed(back):
        k = int(w[k])
        o.append(k)
    return [c[k] for k in reversed(o)]


def wanted(maps, ids, come, go, moment=3, tiny=30):
    """Which faces are shown, per picture: they come when they have come[0]
    pixels and are not thinner than come[1] (area / perimeter), and stay until
    they are below go; what shows up only for a moment stays away.
    ids: per picture the names of its polygons"""
    def ok(f, l):
        return f[1] >= l[0] and f[1] >= l[1] * f[2]

    def sweep(order):
        res, last = {}, {}
        for t in order:
            fc = maps[t][0]
            r = [ok(f, go) if f[0] < 0 else ok(f, come) or (ok(f, go) and abs(last.get(ids[t][f[0]], -9) - t) <= 2)
                 for f in fc]
            for f, g in zip(fc, r):
                if g and f[0] >= 0:
                    last[ids[t][f[0]]] = t
            res[t] = r
        return res
    a, b = sweep(range(len(maps))), sweep(range(len(maps) - 1, -1, -1))
    w = [[x or y for x, y in zip(a[t], b[t])] for t in range(len(maps))]
    seen = collections.defaultdict(dict)
    for t in range(len(maps)):
        for f, g in zip(maps[t][0], w[t]):
            if g and f[0] >= 0:
                q = seen[ids[t][f[0]]]
                q[t] = q.get(t, 0) + f[1]
    for k, d in seen.items():
        ts = sorted(d)
        run = [ts[0]]
        for t in ts[1:] + [10 ** 9]:
            if t - run[-1] > 1:
                if len(run) < moment and max(d[u] for u in run) < tiny:
                    for u in run:
                        for i, f in enumerate(maps[u][0]):
                            if f[0] >= 0 and ids[u][f[0]] == k:
                                w[u][i] = False
                run = []
            run.append(t)
    return w


def outlines(m, want, track):
    """{((x, y), (x, y)): (track, track)}, -1 = nothing there; faces that are
    not wanted join the neighbour they share the most with"""
    fc, ed = [list(f) for f in m[0]], {k: list(v) for k, v in m[1].items()}
    by = collections.defaultdict(set)
    for k, v in ed.items():
        for q in v:
            if q is not None:
                by[q].add(k)
    for i in sorted((i for i in range(len(fc)) if not want[i]), key=lambda i: fc[i][1]):
        share = {}
        for k in sorted(by[i]):
            v = ed[k]
            o = v[0] if v[1] == i else v[1]
            if o is not None and o != i:
                a, b = k
                share[o] = share.get(o, 0) + ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** .5
        if not share:
            continue
        # (small things must not dissolve into nothing)
        o = max(share, key=lambda q: share[q] * (.02 if fc[q][0] < 0 and fc[i][0] >= 0 else 1))
        fc[i][0] = fc[o][0]
        for k in by[i]:
            ed[k] = [o if q == i else q for q in ed[k]]
        by[o] |= by[i]
        fc[o][1] += fc[i][1]

    def s(q):
        return -1 if q is None or fc[q][0] < 0 else track[fc[q][0]]
    out = {}
    for k, (a, b) in ed.items():
        a, b = s(a), s(b)
        if a != b:
            out[k] = (min(a, b), max(a, b))
    return out


def codes(span, maps, planes, exe, every=2, rounds=1000000):
    """a number per track, so that the blitter has the least to do"""
    import subprocess
    used = set(s for m in maps for v in m.values() for s in v if s >= 0)
    ids = sorted(used, key=lambda s: span[s])       # (veccode wants them in time's order)
    num = {s: i for i, s in enumerate(ids)}
    pics = range(0, len(maps), every)
    o = ['%d %d %d %d' % (len(ids), planes, len(pics), every)]
    for s in ids:
        o.append('%d %d' % tuple(span[s]))
    for t in pics:
        bx, pr = {}, collections.Counter()
        for ((x0, y0), (x1, y1)), (a, b) in maps[t].items():
            r = (min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1))
            for s in (a, b):
                if s >= 0:
                    q = bx.get(s, r)
                    bx[s] = (min(q[0], r[0]), max(q[1], r[1]), min(q[2], r[2]), max(q[3], r[3]))
            if y0 != y1 and (x0 or x1):
                pr[(a, b)] += 55 + 4 * max(abs(x0 - x1), abs(y0 - y1))
        o.append(' '.join([str(len(bx))] + ['%d %d %d %d %d' % (num[s], r[0] >> 4, max(r[1] - 1, 0) >> 4, r[2], r[3])
                                            for s, r in bx.items()]))
        o.append(' '.join([str(len(pr))] + ['%d %d %d' % (num.get(a, -1), num.get(b, -1), w) for (a, b), w in pr.items()]))
    r = subprocess.run([exe, str(rounds)], input='\n'.join(o), capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('veccode: ' + r.stderr)
    print(r.stderr.strip())
    code = {-1: 0}
    code.update((s, int(c)) for s, c in zip(ids, r.stdout.split()))
    return code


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


def finish(T, gap=6):
    """Leaves out edges that need no line (level, or on the left border) and
    the points only they used, and numbers the points.
    -> [(points, edges, new points, planes filled up to the left border)]"""
    runs, done = {}, []
    for k, (pos, ed, dead) in enumerate(T):
        gone = set(dead)
        for q in list(runs):
            if q[0] in gone or q[1] in gone or ed.get(q[:2]) != q[2]:
                done.append((q, runs.pop(q)))
        for (a, b), m in ed.items():
            if not (pos[a][1] == pos[b][1] or pos[a][0] == pos[b][0] == 0):
                runs.setdefault((a, b, m), []).append(k)
            elif (a, b, m) not in runs:
                runs[(a, b, m)] = []
    done += runs.items()
    keep = [{} for _ in T]
    for (a, b, m), need in done:
        last = None
        for k in need:
            # (not worth ending it for a few pictures)
            for j in range(last + 1 if last is not None and k - last <= gap else k, k + 1):
                keep[j][(a, b)] = m
            last = k
    out, slot = [], {}
    for k, (pos, ed, dead) in enumerate(T):
        use = set(s for q in keep[k] for s in q)
        for s in [s for s in slot if s in dead or s not in use]:
            del slot[s]
        used, new = set(slot.values()), sorted((s for s in use if s not in slot), key=lambda s: pos[s])
        free, n = [], 0
        while len(free) < len(new):
            if n not in used:
                free.append(n)
            n += 1
        # neighbours one after the other
        order = []
        while new:
            p = pos[order[-1]] if order else pos[new[0]]
            order.append(new.pop(min(range(len(new)), key=lambda i: abs(pos[new[i]][0] - p[0]) + abs(pos[new[i]][1] - p[1]))))
        slot.update(zip(order, free))
        fresh = set(free)
        # the player moves all points up to the last one: when there are too
        # many gaps, points from the end move there
        by = {n: s for s, n in slot.items()}
        gaps = [f for f in range(max(by, default=-1) + 1) if f not in by]
        if len(gaps) > 4 + len(by) // 8:
            while gaps and gaps[0] < max(by):
                n = max(by)
                s, f = by.pop(n), gaps.pop(0)
                slot[s] = f
                by[f] = s
                fresh.discard(n)
                fresh.add(f)
        left = 0
        for (a, b), m in ed.items():
            if pos[a][0] == pos[b][0] == 0 and pos[a][1] != pos[b][1]:
                left |= m
        # screen points: the dot of an edge is the last pixel left of it
        out.append(({slot[s]: (max(pos[s][0] - 1, 0), pos[s][1]) for s in use},
                    {tuple(sorted((slot[a], slot[b]))): m for (a, b), m in keep[k].items()}, fresh, left))
    return out


def rects(f, planes):
    """per plane: first word, words, first row, rows (0 = empty)"""
    pos, ed, fresh, left = f
    r = []
    for p in range(planes):
        q = [pos[s] for e, m in ed.items() if m >> p & 1 for s in e]
        if not q:
            assert not left >> p & 1
            r.append((0, 0, 0, 0))
            continue
        x0 = 0 if left >> p & 1 else min(x for x, y in q) >> 4
        x1 = max(x for x, y in q) >> 4
        y0, y1 = min(y for x, y in q), max(y for x, y in q)
        r.append((x0, x1 - x0 + 1, y0, y1 - y0))
    return r


def boxes(F, planes, change=2500, most=40):
    """the areas for all pictures: they may be bigger than needed when that
    saves a change (which is worth so many colour clocks)"""
    R = [rects(f, planes) for f in F]
    out = [[None] * planes for _ in F]
    for p in range(planes):
        q = [(r[p][0], r[p][0] + r[p][1], r[p][2], r[p][2] + r[p][3]) if r[p][1] else None for r in R]
        best, back = [0] + [1e18] * len(q), [0] * (len(q) + 1)
        for i in range(len(q)):
            u, need = None, 0
            for j in range(i, min(len(q), i + most)):
                if q[j]:
                    need += (q[j][1] - q[j][0]) * (q[j][3] - q[j][2])
                    u = q[j] if u is None else (min(u[0], q[j][0]), max(u[1], q[j][1]), min(u[2], q[j][2]), max(u[3], q[j][3]))
                area = (u[1] - u[0]) * (u[3] - u[2]) if u else 0
                c = best[i] + change + 5 * (area * (j + 1 - i) - need)
                if c < best[j + 1]:
                    best[j + 1], back[j + 1] = c, (i, u)
        j = len(q)
        while j:
            i, u = back[j]
            for k in range(i, j):
                out[k][p] = (u[0], u[1] - u[0], u[2], u[3] - u[2]) if u else (0, 0, 0, 0)
            j = i
    return out


def cost(f, planes):
    """how long a picture takes a plain A500 (estimate, colour clocks)"""
    pos, ed, fresh, left = f
    c = 0
    for (a, b), m in ed.items():
        if pos[a][1] != pos[b][1] and (pos[a][0] or pos[b][0]):
            c += 50 + bin(m).count('1') * (55 + 4 * max(abs(pos[a][0] - pos[b][0]), abs(pos[a][1] - pos[b][1])))
    return c + 5 * sum(r[1] * r[3] for r in rects(f, planes))


def draw_shades(polys, w, h):
    from PIL import Image, ImageDraw
    im = Image.fromarray(np.zeros((h, w), np.uint8))
    d = ImageDraw.Draw(im)
    for c, p, ids in polys:
        if len(p) > 2:
            d.polygon([tuple(q) for q in p], fill=int(c))
    return np.asarray(im)


def draw_lines(f):
    """what the player shows: one dot per row of an edge, filled from the right"""
    pos, ed = f[:2]
    b = np.zeros((H + 1, W), np.uint8)
    for (i, j), m in ed.items():
        (x0, y0), (x1, y1) = pos[i], pos[j]
        if y0 > y1:
            x0, y0, x1, y1 = x1, y1, x0, y0
        dy, dx, a = y1 - y0, x1 - x0, abs(x1 - x0)
        if dy:
            r = np.arange(dy)
            k = (2 * a * r + dy) // (2 * dy) if dy > a else -((-r * a) // dy)
            np.bitwise_xor.at(b, (y0 + r, x0 + (k if dx >= 0 else -k)), m)
    return np.bitwise_xor.accumulate(b[:H, ::-1], axis=1)[:, ::-1]


# ------------------------------------------------------------------ bits
def lengths(c, limit=8):
    """{symbol: count} -> {symbol: length of its code} (package-merge)"""
    leaf = sorted(((n, (k,)) for k, n in c.items()), key=lambda x: (x[0], repr(x[1])))
    p = []
    for _ in range(limit):
        p = [(p[i][0] + p[i + 1][0], p[i][1] + p[i + 1][1]) for i in range(0, len(p) - 1, 2)]
        p = list(heapq.merge(leaf, p, key=lambda x: x[0]))
    L = collections.Counter()
    for n, ks in p[:2 * len(leaf) - 2]:
        L.update(ks)
    return dict(L)


class Alphabet:
    """Symbols with codes of up to 8 bits; the rare ones are ESC and raw bits"""

    def __init__(self, raw, most):
        self.raw, self.most, self.count = raw, most, collections.Counter()

    def build(self):
        n = sum(self.count.values())
        by = [k for k, v in self.count.most_common(230) if v > max(1, n / 3000) or not self.raw]
        by = [k for k in by if k != 'far' and not (isinstance(k, int) and k > self.most)]
        best = None
        for m in sorted((set(range(1, len(by) + 1, max(1, len(by) // 16))) if self.raw else set()) | {len(by)}):
            c = {k: self.count[k] for k in by[:m]}
            esc = n - sum(c.values())
            c['ESC'] = max(1, esc)
            L = lengths(c)
            b = sum(L[k] * v for k, v in c.items()) + esc * self.raw
            if best is None or b < best[0]:
                best = (b, L)
        self.bits, L = best
        # the table: 256 entries, by the next 8 bits
        self.code, self.table, at = {}, [], 0
        for k in sorted(L, key=lambda k: (L[k], repr(k))):
            self.code[k] = (at >> (8 - L[k]), L[k])
            self.table += [k] * (1 << (8 - L[k]))
            at += 1 << (8 - L[k])
        assert at == 256


def chains(new, acc):
    """New edges {(a, b): planes} as chains [(start, [(planes, next), ...])].
    acc: which planes the edges a point has already have in common; all edges
    around a point cancel out, so the last one's planes ('D') are known"""
    adj = collections.defaultdict(dict)
    for (a, b), m in new.items():
        adj[a][b] = adj[b][a] = m
    out = []
    while True:
        l = [p for p in adj if adj[p]]
        if not l:
            return out
        odd = [p for p in l if len(adj[p]) & 1]
        s = p = min(odd or l, key=lambda p: (not (len(adj[p]) == 1 and acc[p] in adj[p].values()), len(adj[p]), p))
        tr = []
        while adj[p]:
            u, _, q, m = min((acc[p] != m, len(adj[q]) & 1 == 0, q, m) for q, m in adj[p].items())
            tr.append((m if u else 'D', q))
            del adj[p][q], adj[q][p]
            acc[p] ^= m
            acc[q] ^= m
            p = q
        out.append((s, tr))


# bits of a rare value, most a table entry can hold
ALPHABETS = (('move', 16, 0), ('gap', 9, 255), ('slot', 9, 255), ('dx', 9, 127), ('dy', 9, 127), ('mask', 0, 255), ('point', 9, 511))
NONE = 0x80000000               # way of a new point


def encode(F, pal, planes, time):
    """-> bytes per picture, bits as 16 bit words, tables; see vecplay.c"""
    A = {k: Alphabet(r, m) for k, r, m in ALPHABETS}
    ops, head = [], bytearray()

    def put(k, s, raw=None):
        A[k].count[s] += 1
        ops.append((k, s, raw))
    edges = []                          # in the player's order
    P, V = {}, {}                       # points and their ways as the player has them
    n = 0
    shown, box, area = {}, [None] * planes, boxes(F, planes)
    for k, f in enumerate(F):
        pos, ed, fresh, left = f
        # head: time to the next picture, colours, areas
        dur = time[k + 1] - time[k] if k + 1 < len(F) else 1
        col = [(s, c) for s, c in sorted(pal[k].items()) if shown.get(s) != c]
        shown.update(col)
        r = area[k]
        new = [p for p in range(planes) if r[p] != box[p]]
        box = r
        assert 1 <= dur <= 4 and len(col) < 64
        head += bytes(((dur - 1) << 6 | len(col), sum(1 << p for p in new)))
        for p in new:
            head += bytes(r[p])
        for s, (r_, g, b) in col:
            head += bytes((s, r_, g << 4 | b))
        # points move on
        n_new = max(pos, default=-1) + 1
        ops.append(('raw', n_new, 9))
        way = {s: (pos[s][0] - P[s][0], pos[s][1] - P[s][1]) for s in pos if s < n and s not in fresh}
        if n:
            d = [(way[s][0] - V[s][0], way[s][1] - V[s][1]) for s in way if V[s] is not None]
            g = tuple(min(127, max(-127, sorted(x[i] for x in d)[len(d) // 2])) for i in (0, 1)) if d else (0, 0)
            put('move', g, (g[0] & 255) << 8 | g[1] & 255)
            last = (0, 0)
            for s in range(n):
                was = V.get(s)
                # what it is without a change
                w = last if was is None else (was[0] + g[0], was[1] + g[1])
                c = (0, 0)
                if s in way:
                    c = (way[s][0] - w[0], way[s][1] - w[1])
                    if max(map(abs, c)) > 127:
                        fresh.add(s)    # too far: a new point
                        c = (0, 0)
                put('move', c, (c[0] & 255) << 8 | c[1] & 255)
                last = V[s] = (w[0] + c[0], w[1] + c[1])
                assert (last[0] * 65536 + last[1]) & 0xffffffff != NONE
        # edges that end, from the back: the last one takes the place
        end = [i for i, (q, m) in enumerate(edges) if q[0] in fresh or q[1] in fresh or ed.get(q) != m]
        at = len(edges)
        for i in reversed(end):
            put('gap', at - i, at - i)
            at = i
            z = edges.pop()
            if i < len(edges):
                edges[i] = z
        put('gap', 0)
        have = set(q for q, m in edges)
        add = {q: m for q, m in ed.items() if q not in have}
        # new points
        at, x, y = -1, 0, 0
        for s in sorted(fresh):
            put('slot', s - at, s - at)
            put('dx', pos[s][0] - x if abs(pos[s][0] - x) < 128 else 'far', pos[s][0])
            put('dy', pos[s][1] - y if abs(pos[s][1] - y) < 128 else 'far', pos[s][1])
            at, (x, y) = s, pos[s]
            V[s] = None
        put('slot', 0)
        P, n = dict(pos), n_new
        for s in range(n):
            V.setdefault(s, (0, 0))
        # new edges
        acc = collections.defaultdict(int)
        for (a, b), m in edges:
            acc[a] ^= m
            acc[b] ^= m
        for s, tr in chains(add, acc):
            put('point', s, s)
            for m, q in tr:
                put('mask', m)
                put('point', q, q)
                e = (min(s, q), max(s, q))
                edges.append((e, ed[e]))
                s = q
            put('mask', 0)
        put('point', 'END')
        assert dict(edges) == ed and len(edges) == len(ed) <= 510 and n <= 500
    # (all kinds of planes have a code: there are no raw bits for them)
    for m in range(1 << planes):
        A['mask'].count[m] += 1
    A['mask'].count['D'] += 1
    A['point'].count['END'] += len(F)   # (never raw)
    for a in A.values():
        a.build()
    for k, s in (('gap', 0), ('slot', 0), ('point', 'END'), ('mask', 0)):
        assert s in A[k].code, k
    assert len(A['mask'].code) == (1 << planes) + 2
    o, nbits = 0, 0
    words = []
    for k, s, raw in ops:
        if k == 'raw':
            q = [(s, raw)]
        elif s in A[k].code:
            q = [A[k].code[s]]
        else:
            q = [A[k].code['ESC'], (raw, A[k].raw)]
        for v, l in q:
            assert 0 <= v < 1 << l
            o, nbits = o << l | v, nbits + l
            while nbits >= 16:
                nbits -= 16
                words.append(o >> nbits)
                o &= (1 << nbits) - 1
    words += [o << (16 - nbits), 0, 0]
    # tables, see struct va_codes
    esc = {k: a.code['ESC'][1] for k, a in A.items()}

    def pairs(a, val):
        return [0 if s == 'ESC' else a.code[s][1] << 8 | val(s) & 255 for s in a.table]
    T = []
    q = [0 if s == 'ESC' else A['move'].code[s][1] for s in A['move'].table]
    T += [q[i] << 8 | q[i + 1] for i in range(0, 256, 2)]
    for s in A['move'].table:
        v = 0 if s == 'ESC' else (s[0] * 65536 + s[1]) & 0xffffffff
        T += [v >> 16, v & 0xffff]
    for k in ('gap', 'slot', 'dx', 'dy'):
        T += pairs(A[k], int)
    T += pairs(A['mask'], lambda s: 32 if s == 'D' else s)
    T += [0 if s == 'ESC' else (0xfff if s == 'END' else s) << 4 | A['point'].code[s][1] for s in A['point'].table]
    T += [esc[k] for k, r, m in ALPHABETS]
    for k, a in A.items():
        n_ = sum(a.count.values())
        print('  %-5s %7d symbols, %6d bytes, %.2f bits' % (k, n_, a.bits / 8, a.bits / max(1, n_)))
    return bytes(head), words, T


# ------------------------------------------------------------- everything
def convert(frames, maps, rgb, planes, time, exe, come, go, log=print, whole=None, **kw):
    """frames, maps: polygons and planar maps of the pictures shown, time:
    their fields -> ([(points, edges, new points, open planes)], [{code: colour}])"""
    import planarmap
    ids = [[planarmap.polygon(p[2]) for p in q] for q in frames]
    shade = [{planarmap.polygon(p[2]): np.array(rgb[p[0]], float) for p in q} for q in frames]
    want = wanted(maps, ids, come, go)
    area, beside = [], []
    for t, (fc, ed, nm) in enumerate(maps):
        a, b = {}, collections.defaultdict(set)
        for f, g in zip(fc, want[t]):
            if g and f[0] >= 0:
                a[ids[t][f[0]]] = a.get(ids[t][f[0]], 0) + f[1]
        for v in ed.values():
            if None not in v:
                x, y = fc[v[0]][0], fc[v[1]][0]
                if x >= 0 and y >= 0 and x != y:
                    b[ids[t][x]].add(ids[t][y])
                    b[ids[t][y]].add(ids[t][x])
        area.append(a)
        beside.append(b)
    C = Tracks(area, lambda k, t: shade[t][k], (1 << planes) - 1, beside, **kw)
    if whole is not None:
        settle(C, area, lambda k, t: shade[t][k], (1 << planes) - 1, np.diff(list(time) + [time[-1] + 1]), **whole)
    E = [outlines(m, want[t], [C.of[t].get(k, -1) for k in ids[t]]) for t, m in enumerate(maps)]
    code = codes(C.span, E, planes, exe)
    pal = [{} for _ in frames]
    for s, q in C.true.items():
        if s in code:
            for t, c in enumerate(steady(q), C.span[s][0]):
                pal[t][code[s]] = c
    lines = [({k: code[a] ^ code[b] for k, (a, b) in ed.items()}, m[2]) for ed, m in zip(E, maps)]
    assert all(v for ed, _ in lines for v in ed.values()), 'a line in no plane'     # (the player would hang)
    T = track(lines, time=time)
    F = finish(T)
    if log:
        c = [cost(f, planes) for f in F]
        log('%d pictures, %d colour tracks, points %.0f (%d), edges %.0f (%d), cost %.0f (%.0f)' % (
            len(F), len(C.span), np.mean([len(f[0]) for f in F]), max(max(f[0], default=0) for f in F) + 1,
            np.mean([len(f[1]) for f in F]), max(len(f[1]) for f in F), np.mean(c), max(c)))
    return F, pal


def pace(costs, time, last, limits, hold=5):
    """The fields to show: the next one follows as soon as a plain A500 has
    it ready.  limits: {fields per picture: cost up to which it can}"""
    c = np.interp(range(last), time, costs)
    out, t = [0], 0
    while True:
        m = c[max(0, t - hold):t + hold + 1].max()
        t += next((d for d in sorted(limits) if m <= limits[d]), max(limits) + 1)
        if t >= last:
            return out
        out.append(t)


def build(name, tag, out, num, den, planes, limits, last=None, **kw):
    """Converts the flight of a VISU scene, writes <out>/<tag>_anim.h.
    A field is num/den animation frames; limits: see pace"""
    import hashlib, os, pickle, subprocess
    from multiprocessing import Pool
    import planarmap, visu, gfxconv
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    src = [os.path.join(root, x) for x in ('tools/host/vadump.c', 'tools/host/xform.c', 'src/common/visu3d.c', 'src/common/visu3d.h')]

    def cached(kind, key, files, make):
        h = hashlib.sha1(repr(key).encode())
        for f in files:
            h.update(open(f, 'rb').read())
        fn = os.path.join(out, '%s_%s.%s' % (tag, kind, h.hexdigest()[:12]))
        if not os.path.exists(fn):
            r = make()
            for f in os.listdir(out):
                if f.startswith('%s_%s.' % (tag, kind)) and not f.endswith('.h'):
                    os.remove(os.path.join(out, f))
            with open(fn, 'wb') as f:
                pickle.dump(r, f)
        return pickle.load(open(fn, 'rb'))

    def make_maps():
        exe = os.path.join(out, 'vadump_' + name)
        subprocess.run(['gcc', '-w', '-O2', '-DSCENE_' + name, '-I' + os.path.join(here, 'host'), '-I' + os.path.join(root, 'src/common'),
                        '-I' + out] + src[:2] + ['-o', exe], check=True)
        raw = os.path.join(out, tag + '_polys.bin')
        with open(raw, 'wb') as f:
            subprocess.run([exe, '0', str(num), str(den), '9999'], stdout=f, check=True)
        fr = [q for t, q in planarmap.load(raw)][:last]
        with Pool() as p:
            return fr, p.map(planarmap.planar, [(q, W, H) for q in fr], chunksize=8)

    def make():
        fr, maps = cached('maps', (name, num, den, last), src + [os.path.join(here, 'planarmap.py'), os.path.join(out, tag + '_scene.h')], make_maps)
        exe = os.path.join(out, 'veccode_' + name)
        subprocess.run(['gcc', '-O3', '-w', '-o', exe, os.path.join(here, 'veccode.c'), '-lm'], check=True)
        rgb = [tuple(min(255, v * 4) for v in c) for c in visu.Scene(os.path.join(root, '../MAIN/DATA', name)).palette]
        time = list(range(0, len(fr), min(limits)))
        for final in (False, True):
            F, pal = convert([fr[t] for t in time], [maps[t] for t in time], rgb, planes, time, exe, **kw)
            if not final:
                time = pace([cost(f, planes) for f in F], time, len(fr), limits)
        return F, pal, time, encode(F, pal, planes, time)
    F, pal, time, (head, bits, tab) = cached('anim', (name, num, den, planes, limits, last, sorted(kw.items())), src + [
        os.path.join(here, x) for x in ('planarmap.py', 'vecanim.py', 'veccode.c')] + [os.path.join(out, tag + '_scene.h')], make)
    print('%s: %d pictures in %d fields, %d + %d bytes' % (name, len(F), time[-1], len(head), 2 * len(bits)))
    h = gfxconv.Header(tag + '_anim.h')
    h.array(tag + '_head', head)
    h.array(tag + '_bits', bits, 'u16')
    h.array(tag + '_tab', tab, 'u16')
    h.define(tag.upper() + '_KEYS', len(F))
    h.write(out)
    return F, pal, time
