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


def polygon(ids):
    """what a polygon is, from picture to picture: its object and vertices"""
    return ids[0][0], frozenset(z for v in ids for z in v[1:] if z >= 0)


def planar(args):
    """-> faces [(number of the polygon or -1 = nothing there, area,
    perimeter)], edges {((x, y), (x, y)): (face, face)}, names {(x, y):
    (vertices, lines)}: which vertices of the model a point is, and which of
    its edges (or borders) meet there, to follow it from picture to picture"""
    polys, w, h = args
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
            vis.append((num, q))
    if not vis:
        return [(-1, w * h, 2 * (w + h))], {}, {}
    lines = shapely.union_all([win.boundary] + [q.boundary for n, q in vis], grid_size=1)
    faces = list(polygonize(getattr(lines, 'geoms', [lines])))
    tree = shapely.STRtree([q for n, q in vis])
    fc = []
    for f in faces:
        pt = f.representative_point()
        best = -1
        for k in tree.query(pt):
            if vis[k][1].covers(pt):
                best = vis[k][0]
                break
        fc.append((best, f.area, f.length))
    # edges with the faces on both sides
    ed = {}
    for i, f in enumerate(faces):
        for r in [f.exterior] + list(f.interiors):
            c = [(int(round(x)), int(round(y))) for x, y in r.coords]
            for a, b in zip(c, c[1:]):
                if a != b:
                    ed.setdefault((a, b) if a < b else (b, a), []).append(i)
    ed = {k: tuple((v + [None])[:2]) for k, v in ed.items()}
    return fc, ed, names(set(p for k in ed for p in k), [polys[n] for n in sorted(set(n for n, q in vis))], w, h)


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
