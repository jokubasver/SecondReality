/* C versions of v3xform.S and v3poly.S */
#include "kernel.h"
struct vout { s32 x, y, z; s16 sx, sy; };
struct xf { s16 m[9]; s16 addx, addy, pad; s32 tx, ty, tz; };
struct v3small { const s16 *pt; s16 n, y0, y1, x, xlast, color; u8 *const *planes; u32 off; };
struct v3box { s16 xmin, xmax, ymin, ymax; };
static s16 proj(s32 a, s32 z, s32 add)
{
    s32 q;
    while (z > 32767) { z >>= 1; a >>= 1; }
    q = a / z;
    if (q > 16000 || q < -16000) return a >= 0 ? 16000 : -16000;
    return (s16)(q + add);
}

void v3_prods(const s16 *c, const u16 *nc, const struct xf *xf, s32 *tab)
{
    int a, i, r;
    for (a = 0; a < 3; a++)
        for (i = 0; i < nc[a]; i++, c++)
            for (r = 0; r < 3; r++)
                *tab++ = ((*c * xf->m[r * 3 + a]) >> 6) + (a < 2 ? 0 : r == 0 ? xf->tx : r == 1 ? xf->ty : xf->tz * 256);
}

void v3_xform(const u16 *vi, const u16 *idx, int n, const struct xf *xf, struct vout *out, const s32 *tab)
{
    while (n-- > 0) {
        int k = *idx++, a, r;
        struct vout *o = out + k;
        s32 s[3] = { 0, 0, 0 };
        for (a = 0; a < 3; a++)
            for (r = 0; r < 3; r++)
                s[r] += tab[vi[k * 3 + a] / 4 + r];
        o->x = s[0]; o->y = s[1]; o->z = s[2] >> 8;
        o->sx = 0x7fff;
        if (o->z >= 64) { o->sx = proj(o->x, o->z, xf->addx); o->sy = proj(o->y, o->z, xf->addy); }
    }
}

int v3_prep(const u16 *pd, const struct vout *vo, s16 *pt, struct v3box *b)
{
    int n = pd[0] & 255, i;
    b->xmin = b->ymin = 32767;
    b->xmax = b->ymax = -32768;
    for (i = 0; i < n; i++) {
        const struct vout *v = vo + pd[3 + i];
        pt[i * 2] = v->sx; pt[i * 2 + 1] = v->sy;
        if (v->sx < b->xmin) b->xmin = v->sx;
        if (v->sx > b->xmax) b->xmax = v->sx;
        if (v->sy < b->ymin) b->ymin = v->sy;
        if (v->sy > b->ymax) b->ymax = v->sy;
    }
    pt[-2] = pt[n * 2 - 2]; pt[-1] = pt[n * 2 - 1];
    return n;
}

int v3_cull(void *a) { (void)a; return -1; }    /* the C version is used */
void v3_sync(void) { k_wait_blitter(); }

static int clampx(s32 x) { x >>= 16; return x < 0 ? 0 : x > 319 ? 319 : x; }
/* calls f for each edge's pixel in each row */
static void rows(const s16 *pt, int n, int y0, int y1, void (*f)(void *, int, s32, int), void *arg)
{
    int i, y;
    for (i = 0; i < n; i++) {
        int xa = pt[i * 2 - 2], ya = pt[i * 2 - 1], xb = pt[i * 2], yb = pt[i * 2 + 1], up = 0, t;
        s32 st;
        if (ya > yb) { t = xa; xa = xb; xb = t; t = ya; ya = yb; yb = t; up = 1; }
        if (ya == yb) continue;
        st = (s32)(((long long)(xb - xa) << 16) / (yb - ya));
        for (y = ya < y0 ? y0 : ya; y < yb && y < y1; y++)
            f(arg, y, (s32)(((long long)xa << 16) + 0x8000 + (long long)st * (y - ya)), up);
    }
}
static void mark(void *sc, int y, s32 x, int up)
{
    (void)up;
    ((u8 *)sc)[y * 40 + (clampx(x) >> 3)] ^= 0x80 >> (clampx(x) & 7);
}
void v3_edges(const s16 *pt, int n, int y0, int y1, u8 *sc) { rows(pt, n, y0, y1, mark, sc); }

static int ed[256][2];
static void small(void *a, int y, s32 x, int up) { (void)a; ed[y][up] = x >> 16; }
void v3_small(const struct v3small *a)
{
    int y, x, p;
    rows(a->pt, a->n, a->y0, a->y1, small, 0);
    for (y = a->y0; y < a->y1; y++) {
        int l = ed[y][0] < ed[y][1] ? ed[y][0] : ed[y][1], r = ed[y][0] + ed[y][1] - l;
        if (l < 0) l = 0;
        if (r > 319) r = 319;
        for (x = l; x <= r; x++)
            for (p = 0; p < 5; p++) {
                u8 *b = a->planes[p] + y * 40 + (x >> 3);
                if ((a->color >> p) & 1) *b |= 0x80 >> (x & 7);
                else *b &= ~(0x80 >> (x & 7));
            }
    }
}

/* without a blitter: fill the rows between the marked pixels */
void v3_blits(u8 *src, u8 *last, u8 *const *planes, u32 off, int mod, int size, int color)
{
    int h = size >> 6, w = (size & 63) * 2, y, x, p, b, in;
    (void)last;
    for (y = 0; y < h; y++, src += w + mod, off += w + mod)
        for (in = 0, x = w - 1; x >= 0; x--) {
            u8 m = 0;
            for (b = 1; b < 256; b <<= 1) {
                if (src[x] & b) { in ^= 1; m |= b; }
                if (in) m |= b;
            }
            src[x] = 0;
            for (p = 0; p < 5; p++)
                if ((color >> p) & 1) planes[p][off + x] |= m;
                else planes[p][off + x] &= ~m;
        }
}
