"""
Hidden surface removal for the vector animations (see vecanim.py).

The polygons of a frame, drawn back to front, become a planar map: faces
(what is visible, one colour each) and the edges between them, on the pixel
grid.  Every edge is there once, with the face on either side, so that
filling the bitplanes from it leaves no gaps.
"""
import numpy as np
import shapely
from shapely.geometry import Polygon, box
from shapely.ops import polygonize


def load(fn):
    """[(animation frame, [(colour, [(x, y), ...], [vertex, ...]), ...]), ...]
    from vadump; a vertex is (object, a, b), see there"""
    d = [int(v) for v in np.fromfile(fn, '<i2')]
    i, out = 0, []
    while d[i] != -2:
        if d[i] == -1:
            out.append((d[i + 1], []))
            i += 2
            continue
        n = d[i]
        q = [d[i + 3 + 4 * k:i + 7 + 4 * k] for k in range(n)]
        out[-1][1].append((d[i + 1], [(x, y) for x, y, a, b in q], [(d[i + 2], a, b) for x, y, a, b in q]))
        i += 3 + 4 * n
    return out


def parts(g):
    if g is None or g.is_empty:
        return []
    if g.geom_type == 'Polygon':
        return [g]
    return [q for x in getattr(g, 'geoms', []) for q in parts(x)]


def areas(g):
    """the polygons of a geometry alone (no left over lines and points)"""
    p = parts(g)
    return p[0] if len(p) == 1 else shapely.MultiPolygon(p) if p else None


def planar(args):
    """-> faces [(colour or -1 = nothing there, area)], edges
    {(x0, y0, x1, y1): (face, face)}, names {(x, y): (vertices, lines)}: which
    vertices of the model a point is, and which of its edges (or borders)
    meet there, to follow it from frame to frame"""
    polys, w, h, min_area, thin = args
    win = box(0, 0, w, h)
    occ, vis = None, []
    for num, (col, pts, ids) in reversed(list(enumerate(polys))):
        if len(pts) < 3:
            continue
        p = Polygon(pts)
        if not p.is_valid:
            p = shapely.union_all(parts(shapely.make_valid(p)))
        p = areas(shapely.intersection(p, win, grid_size=1))
        if p is None or p.area < 1:
            continue
        v = p if occ is None else shapely.difference(p, occ, grid_size=1)
        occ = p if occ is None else areas(shapely.union(occ, p, grid_size=1))
        for q in parts(v):
            vis.append((col, q, num))
    if not vis:
        return [(-1, w * h)], {}, {}
    lines = shapely.union_all([win.boundary] + [q.boundary for c, q, n in vis], grid_size=1)
    faces = list(polygonize(getattr(lines, 'geoms', [lines])))
    tree = shapely.STRtree([q for c, q, n in vis])
    fc = []
    for f in faces:
        pt = f.representative_point()
        best = -1
        for k in tree.query(pt):
            if vis[k][1].covers(pt):
                best = vis[k][0]
                break
        fc.append([best, f.area])
    # edges with the faces on both sides
    ed = {}
    for i, f in enumerate(faces):
        for r in [f.exterior] + list(f.interiors):
            c = [(int(round(x)), int(round(y))) for x, y in r.coords]
            for a, b in zip(c, c[1:]):
                if a == b:
                    continue
                k = (a, b) if a < b else (b, a)
                ed.setdefault(k, []).append(i)
    ed = {k: (v + [None])[:2] for k, v in ed.items()}
    # tiny and sliver faces join the neighbour they share the most with
    per = [0.0] * len(faces)
    for (a, b), v in ed.items():
        L = ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5
        for q in v:
            if q is not None:
                per[q] += L
    for i in sorted(range(len(faces)), key=lambda i: fc[i][1]):
        if fc[i][1] >= min_area and fc[i][1] >= thin * per[i]:
            continue
        share = {}
        for (a, b), v in ed.items():
            if i in v:
                o = v[0] if v[1] == i else v[1]
                if o is not None and o != i:
                    L = ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5
                    share[o] = share.get(o, 0) + L
        if share:
            # small things must not dissolve into nothing
            o = max(share, key=lambda q: share[q] * (0.02 if fc[q][0] < 0 and fc[i][0] >= 0 else 1))
            fc[i][0] = fc[o][0]
            for k, v in ed.items():
                if i in v:
                    ed[k] = [o if q == i else q for q in v]
            fc[o][1] += fc[i][1]
    ed = {k: v for k, v in ed.items() if v[0] != v[1]}
    return fc, ed, names(set(p for k in ed for p in k), [polys[n] for n in sorted(set(n for c, q, n in vis))], w, h)


def names(points, polys, w, h):
    at, lines, seg = {}, [], []
    for col, pts, ids in polys:
        for i in range(len(pts)):
            at.setdefault(pts[i], set()).add(ids[i])
            a, b = ids[i - 1], ids[i]
            # the edge a cut off point lies on belongs to its two vertices
            q = set(z for o, u, v in (a, b) for z in ((u, v) if v >= 0 else (u,)))
            if len(q) == 2 and pts[i - 1] != pts[i]:
                lines.append((a[0],) + tuple(sorted(q)))
                seg.append(pts[i - 1] + pts[i])
    out = {}
    s = np.array(seg, float).reshape(-1, 4)
    A, D = s[:, :2], s[:, 2:] - s[:, :2]
    L = (D ** 2).sum(1)
    for p in points:
        v = np.array(p, float) - A
        t = np.clip((v * D).sum(1) / L, 0, 1)
        near = np.nonzero(((v - t[:, None] * D) ** 2).sum(1) < 0.8)[0]
        ln = set(lines[k] for k in near)
        for k, on in enumerate((p[0] == 0, p[0] == w, p[1] == 0, p[1] == h)):
            if on:
                ln.add((-1, k))
        out[p] = (frozenset(at.get(p, ())), frozenset(ln))
    return out
