"""Palette selection and dithering for 12 bit Amiga palettes.

Median cut spends its colours on the large areas and loses small bright
or faint details (highlights, line drawings).  This picks the palette by
k-means with softened pixel counts, refines it on the 12 bit colour grid
against the error seen after dithering at a small viewing distance, and
dithers with error diffusion."""
import numpy as np

W = np.array([0.55, 0.77, 0.33])        # sqrt of the luma-like weights used for distances


def _hist(rgb, power):
    c, inv, n = np.unique(rgb.reshape(-1, 3), axis=0, return_inverse=True, return_counts=True)
    return c.astype(float), inv.reshape(-1), n.astype(float) ** power


def _snap(p):
    return np.clip(np.round(p / 17.0), 0, 15) * 17.0


def choose_palette(rgb, n, fixed=(), power=0.6, iters=40):
    """rgb: h x w x 3 (0..255).  Returns n x 3 colours on the 12 bit grid;
    'fixed' colours come first and stay."""
    c, _, w = _hist(rgb, power)
    pal = [np.array(f, float) for f in fixed]
    if not pal:
        pal = [_snap(c[np.argmax(w)])]
    # farthest-point start, weighted by the counts
    while len(pal) < n:
        d = np.min([(((c - p) * W) ** 2).sum(1) for p in pal], axis=0)
        pal.append(c[np.argmax(d * w ** 0.5)].copy())
    pal = np.array(pal)
    nf = len(fixed)
    for _ in range(iters):
        d = (((c[:, None] - pal[None]) * W) ** 2).sum(2)
        k = d.argmin(1)
        for i in range(nf, n):
            m = k == i
            if m.any():
                pal[i] = (c[m] * w[m, None]).sum(0) / w[m].sum()
            else:
                pal[i] = c[np.argmax(d.min(1) * w)]
    pal = _snap(pal)

    # descent on the 12 bit grid
    def cost(p):
        return ((((c[:, None] - p[None]) * W) ** 2).sum(2).min(1) * w).sum()
    best = cost(pal)
    for _ in range(6):
        changed = False
        for i in range(nf, n):
            for ch in range(3):
                for s in (-17.0, 17.0):
                    q = pal.copy()
                    q[i, ch] += s
                    if 0 <= q[i, ch] <= 255:
                        v = cost(q)
                        if v < best - 1e-6:
                            best, pal, changed = v, q, True
        if not changed:
            break
    return pal


def dither(rgb, pal, strength=0.85, near=0):
    """Serpentine Floyd-Steinberg.  Returns h x w indices.  near: only use
    the that many palette colours nearest to a pixel's own colour (no stray
    dots of quite another hue, for pictures that get magnified)."""
    h, w, _ = rgb.shape
    P = [tuple(p) for p in pal]
    Pw = np.array(pal) * W
    buf = [[list(map(float, px)) for px in row] for row in rgb.tolist()]
    out = np.zeros((h, w), int)
    cache = {}
    if near:
        D = (((rgb[:, :, None] - np.array(pal)[None, None]) * W) ** 2).sum(-1)
        cand = np.argsort(D, -1, kind='stable')[..., :near]
    for y in range(h):
        rng = range(w) if not y & 1 else range(w - 1, -1, -1)
        s = 1 if not y & 1 else -1
        row, nxt = buf[y], buf[y + 1] if y + 1 < h else None
        for x in rng:
            r, g, b = row[x]
            key = (int(r) >> 1, int(g) >> 1, int(b) >> 1)
            i = None if near else cache.get(key)
            if near:
                c = cand[y, x]
                i = int(c[(((np.array((r, g, b)) * W) - Pw[c]) ** 2).sum(1).argmin()])
            elif i is None:
                i = cache[key] = int((((np.array((r, g, b)) * W) - Pw) ** 2).sum(1).argmin())
            out[y, x] = i
            p = P[i]
            e = [max(-48.0, min(48.0, (v - q))) * strength for v, q in zip((r, g, b), p)]
            X = x + s
            if 0 <= X < w:
                t = row[X]
                for k in range(3): t[k] += e[k] * 0.4375
            if nxt:
                t = nxt[x]
                for k in range(3): t[k] += e[k] * 0.3125
                if 0 <= X < w:
                    t = nxt[X]
                    for k in range(3): t[k] += e[k] * 0.0625
                X = x - s
                if 0 <= X < w:
                    t = nxt[X]
                    for k in range(3): t[k] += e[k] * 0.1875
    return out


def seen_error(rgb, idx, pal, sigma=1.2):
    """rms difference (0..255) after a small viewing blur."""
    r = int(3 * sigma)
    g = np.exp(-np.arange(-r, r + 1) ** 2 / (2 * sigma * sigma))
    g /= g.sum()
    d = (np.array(pal)[idx] - rgb).astype(float)
    for ax in (0, 1):
        d = np.apply_along_axis(lambda v: np.convolve(np.pad(v, r, mode='edge'), g, 'valid'), ax, d)
    return float(np.sqrt((d ** 2).mean()))


def picture(rgb, n, fixed=(), candidates=((0.35, 0.85), (0.6, 0.85), (0.8, 0.85), (1.0, 0.85))):
    """Best of a few palettes by the error seen after dithering."""
    best = None
    for power, st in candidates:
        pal = choose_palette(rgb, n, fixed, power)
        idx = dither(rgb, pal, st)
        e = seen_error(rgb, idx, pal)
        if best is None or e < best[0]:
            best = (e, idx, pal)
    return best
