/*
 * Amiga port of the VISU vector engine (Sami Tammilehto / Future Crew).
 *
 * Mirrors the original pipeline: animation stream -> object matrices,
 * camera applied, objects sorted by distance, per object a precalculated
 * polygon order list is chosen, back faces are culled, flat shading from a
 * fixed light vector, near plane clipping and projection.  Polygons are
 * filled with the blitter: the CPU marks the edges in a scratch plane, the
 * blitter fills it and stamps it into the 5 bitplanes in the right colour.
 *
 * Coordinates are scaled by 1/8 so object vertices fit in 16 bits.
 */
#include "visu3d.h"

#define SHIFT 3
#define ZMIN (512 >> SHIFT)
#define BPR 40

int v3_polys_drawn;
u16 v3_rec[64];                 /* 65536 / n */
u32 v3_ed[256];                 /* row buffer of v3_small */
#ifdef V3PROF
/* profiling: raster lines spent waiting for the blitter / in v3_draw */
u32 v3_prof_wait, v3_prof_total;
static inline int v3_line(void) { return ((*(volatile u16 *)0xdff004 & 1) << 8) | (*(volatile u16 *)0xdff006 >> 8); }
static void wblit_prof(void)
{
    int a = v3_line(), b;
    k_wait_blitter();
    b = v3_line();
    v3_prof_wait += b >= a ? b - a : b + 313 - a;
}
#define wblit wblit_prof
/* section timers (colour clocks): PB(i) ... PE(i) */
static u32 psec[9], pt0[9];
static inline u32 v3_now(void)
{
    u32 f, l;
    do {
        f = k_frames;
        l = *(volatile u32 *)0xdff004 & 0x1ffff;
    } while (f != k_frames);
    /* 256 units per line (313 * 256 per frame, by shifts) */
    return (f << 16) + (f << 14) - (f << 11) + (f << 8) + (l & 0x1ff00) + (l & 0xff);
}
#if V3PROF > 1
#define PB(i) (pt0[i] = v3_now())
#define PE(i) (psec[i] += v3_now() - pt0[i])
#else
#define PB(i) ((void)((i) ? 0 : (pt0[0] = v3_now())))
#define PE(i) ((void)((i) ? 0 : (psec[0] += v3_now() - pt0[0])))
#endif
void v3_prof(int i, int end) { if (end) psec[i] += v3_now() - pt0[i]; else pt0[i] = v3_now(); }
#else
#define wblit k_wait_blitter
#define PB(i) ((void)0)
#define PE(i) ((void)0)
#endif

static const s16 light[3] = { 12118, 10603, 3030 };

#include "avistan.h"

/* ------------------------------------------------------------ animation */
void v3_init(struct v3scene *s)
{
    int i;
    v3_rec[1] = 0;              /* one row: no step needed */
    v3_rec[2] = 32767;          /* (signed) */
    for (i = 3; i < 64; i++)
        v3_rec[i] = (65536 + i / 2) / i;
    s->si = 0;
    s->sp = s->streams[0];
    s->wrapped = 0;
    s->fov = 0;
    memset(s->r0, 0, sizeof(s->r0));
    memset(s->on, 0, sizeof(s->on));
}

static s32 lsget(struct v3scene *s, int f)
{
    const u8 *p = s->sp;
    s32 l;
    switch (f & 3) {
    case 0: return 0;
    case 1: l = (s8)p[0]; s->sp += 1; return l;
    case 2: l = p[0] | ((s32)(s8)p[1] << 8); s->sp += 2; return l;
    default:
        l = p[0] | ((s32)p[1] << 8) | ((s32)p[2] << 16) | ((s32)(s8)p[3] << 24);
        s->sp += 4;
        return l;
    }
}

void v3_step(struct v3scene *s)
{
    int onum = 0;
    s->frame++;
    for (;;) {
        int a = *s->sp++, b;
        u32 pf;
        s32 *r;
        if (a == 0xff) {
            a = *s->sp++;
            if (a <= 0x7f) {
                s->fov = a << 8;
                return;
            } else if (a == 0xff) {
                if (++s->si >= s->nstreams) {
                    s->si = 0;
                    s->wrapped = 1;
                }
                s->sp = s->streams[s->si];
                memset(s->r0, 0, sizeof(s->r0));
                continue;
            }
        }
        if ((a & 0xc0) == 0xc0) {
            onum = (a & 0x3f) << 4;
            a = *s->sp++;
        }
        onum = (onum & 0xff0) | (a & 0xf);
        if ((a & 0xc0) == 0x80) s->on[onum] = 1;
        else if ((a & 0xc0) == 0x40) s->on[onum] = 0;
        r = s->r0[onum < V3_MAXINST ? onum : 0];
        pf = 0;
        switch (a & 0x30) {
        case 0x10: pf = s->sp[0]; s->sp += 1; break;
        case 0x20: pf = s->sp[0] | (s->sp[1] << 8); s->sp += 2; break;
        case 0x30: pf = s->sp[0] | (s->sp[1] << 8) | ((u32)s->sp[2] << 16); s->sp += 3; break;
        }
        r[9] += lsget(s, pf);
        r[10] += lsget(s, pf >> 2);
        r[11] += lsget(s, pf >> 4);
        if (pf & 0x40) {
            for (b = 0; b < 9; b++)
                if (pf & (0x80 << b)) r[b] += lsget(s, 2);
        } else {
            for (b = 0; b < 9; b++)
                if (pf & (0x80 << b)) r[b] += lsget(s, 1);
        }
    }
}

/* ------------------------------------------------------------ maths */
#define mul16(a, b) muls16((a), (b))

/* (a * m) >> 14 for a 32 bit a and 16 bit m without 64 bit maths */
static inline s32 mul32x16(s32 a, s16 m)
{
    s32 hi = a >> 14, lo = a & 0x3fff;
    /* |hi| < 32768 for |a| < 2^29 */
    return muls16(hi, m) + (muls16(lo, m) >> 14);
}

/* n / d for d > 0, fast path with divs.w */
static inline s32 sdiv(s32 n, s32 d)
{
    while (d > 32767) {
        d >>= 1;
        n >>= 1;
    }
    if (n >= (d << 15) || n <= -(d << 15))
        return n > 0 ? 32767 : -32767;
    {
        s16 q;
#ifdef __m68k__
        __asm__("divs.w %2,%0" : "=d"(q) : "0"(n), "d"((s16)d) : "cc");
#else
        q = n / d;
#endif
        return q;
    }
}

struct mat { s16 m[9]; s32 x, y, z; };

static s32 mulx, muly;
static struct mat W;            /* current object world matrix */
struct vout { s32 x, y, z; s16 sx, sy; };
struct xf { s16 m[9]; s16 addx, addy, pad; s32 tx, ty, tz; };
#define NEAR 0x7fff             /* sx of vertices in front of the near plane */
/* v3xform.S */
void v3_prods(const s16 *c, const u16 *nc, const struct xf *xf, s32 *tab);
void v3_xform(const u16 *vi, const u16 *idx, int n, const struct xf *xf, struct vout *out, const s32 *tab);
/* v3poly.S; polygons as x, y pairs, the last point also in front */
struct v3small { const s16 *pt; s16 n, y0, y1, x, xlast, color; u8 *const *planes; u32 off; };
struct v3cull {
    const u16 *list, *pd;
    const s16 *n, *v;
    const u16 **vis;
    u16 *stamps, *vlist;
    u16 stamp;
    s16 cx, cy, cz;
};
struct v3box { s16 xmin, xmax, ymin, ymax; };
int v3_prep(const u16 *pd, const struct vout *vo, s16 *pt, struct v3box *box);
void v3_edges(const s16 *pt, int n, int y0, int y1, u8 *sc);
void v3_small(const struct v3small *a);
void v3_blits(u8 *src, u8 *last, u8 *const *planes, u32 off, int mod, int size, int color);
int v3_cull(struct v3cull *a);
void v3_sync(void);
static s32 prods[V3_MAXC * 3];
static struct vout vo[V3_MAXV];
static s16 lx, ly, lz;          /* light in object space */

static void set_fov(int fov, int half)
{
    int bx = fov >> 1;
    if (bx < 8 * 64) bx = 8 * 64;
    if (bx > 16383) bx = 16383;
    mulx = (half * (s32)avistan[bx >> 6]) >> 8;
    if (mulx > 511) mulx = 511;
    muly = (mulx * 225) >> 8;
}

static void world(const s32 *cam, const s32 *obj)
{
    int r, c;
    for (r = 0; r < 3; r++)
        for (c = 0; c < 3; c++)
            W.m[r * 3 + c] = (mul16(cam[r * 3], obj[c]) + mul16(cam[r * 3 + 1], obj[3 + c]) +
                              mul16(cam[r * 3 + 2], obj[6 + c])) >> 14;
    {
        s32 ox = obj[9] >> SHIFT, oy = obj[10] >> SHIFT, oz = obj[11] >> SHIFT;
        W.x = mul32x16(ox, cam[0]) + mul32x16(oy, cam[1]) + mul32x16(oz, cam[2]) + (cam[9] >> SHIFT);
        W.y = mul32x16(ox, cam[3]) + mul32x16(oy, cam[4]) + mul32x16(oz, cam[5]) + (cam[10] >> SHIFT);
        W.z = mul32x16(ox, cam[6]) + mul32x16(oy, cam[7]) + mul32x16(oz, cam[8]) + (cam[11] >> SHIFT);
    }
}

static s32 single_z(const struct v3obj *o, int v)
{
    const s16 *p = o->v + v * 3;
    return ((mul16(W.m[6], p[0]) + mul16(W.m[7], p[1]) + mul16(W.m[8], p[2])) >> 14) + W.z;
}

static struct v3screen *S;

static struct xf xf;
static u16 vstamp[V3_MAXV], stamp = 1;
static u16 vlist[V3_MAXV];
static s32 cx, cy, cz;          /* camera position in object space */

/* v * 2^28 / (a^2 + b^2 + c^2); saturated (shrunken objects have small
 * columns and big ratios: a wrapped result put the camera on the wrong
 * side of faces) */
static s32 unscale(s32 v, s16 a, s16 b, s16 c)
{
    u32 ss = (u32)muls16(a, a) + (u32)muls16(b, b) + (u32)muls16(c, c), r;
    s32 hi, lim;
    if ((ss >> 14) == 0)
        return v;
    if ((ss >> 14) - 16300 < 168)
        return v;                           /* unit length: as it is */
    r = (1ul << 28) / (ss >> 14);           /* 1.0 = 16384 */
    hi = v >> 14;
    lim = 0x3fffffff / (s32)r;
    if (hi > lim) return 0x3fffffff;
    if (hi < -lim) return -0x3fffffff;
    {
        s32 lo = v & 0x3fff;            /* lo * r / 2^14 without overflow */
        return hi * (s32)r + lo * (s32)(r >> 14) + ((lo * (s32)(r & 0x3fff)) >> 14);
    }
}

/* per object setup: transform matrix, light and camera in object space */
static void setup_object(void)
{
    int i;
    /* rows 0/1 premultiplied with the projection factors (mulx < 512) */
    for (i = 0; i < 3; i++) {
        xf.m[i] = (mul16(W.m[i], mulx)) >> 8;
        xf.m[3 + i] = (mul16(W.m[3 + i], muly)) >> 8;
        xf.m[6 + i] = W.m[6 + i];
    }
    xf.tx = W.x * mulx;
    xf.ty = W.y * muly;
    xf.tz = W.z;
    xf.addx = S->addx;
    xf.addy = S->addy;
    lx = (mul16(W.m[0], light[0]) + mul16(W.m[3], light[1]) + mul16(W.m[6], light[2])) >> 14;
    ly = (mul16(W.m[1], light[0]) + mul16(W.m[4], light[1]) + mul16(W.m[7], light[2])) >> 14;
    lz = (mul16(W.m[2], light[0]) + mul16(W.m[5], light[1]) + mul16(W.m[8], light[2])) >> 14;
    /* camera (origin) in object space: -M^T T */
    {
        s32 x = -(mul32x16(W.x, W.m[0]) + mul32x16(W.y, W.m[3]) + mul32x16(W.z, W.m[6]));
        s32 y = -(mul32x16(W.x, W.m[1]) + mul32x16(W.y, W.m[4]) + mul32x16(W.z, W.m[7]));
        s32 z = -(mul32x16(W.x, W.m[2]) + mul32x16(W.y, W.m[5]) + mul32x16(W.z, W.m[8]));
        /* the matrix can scale the object's axes (U2A's mother ship by
         * 0.77/0.77/0.88): M^-1 = diag(1 / |column|^2) M^T, so each
         * coordinate is divided by its column's squared length (in
         * 2^28 units); without this, faces seen nearly edge on came out
         * on the wrong side */
        cx = unscale(x, W.m[0], W.m[3], W.m[6]);
        cy = unscale(y, W.m[1], W.m[4], W.m[7]);
        cz = unscale(z, W.m[2], W.m[5], W.m[8]);
    }
}

/* ------------------------------------------------------------ filling */

static int sc_idx;
/* polygons up to 32 pixels wide and this many rows high are cheaper with
 * the CPU than with 7 blits */
#ifndef V3_SMALL
#define V3_SMALL 8
#endif

static void v3_fill(struct v3screen *scr, int n, const s16 *pt, const struct v3box *box, int color)
{
    int xmin = box->xmin, xmax = box->xmax, ymin = box->ymin, ymax = box->ymax;
    int y0, y1, wx0, wx1, w;
    u8 *sc;
#ifdef V3_HOOK_FILL
    V3_HOOK_FILL(n, pt, color);           /* host test harness */
#endif
    y0 = ymin < scr->clipy0 ? scr->clipy0 : ymin;
    y1 = ymax > scr->clipy1 ? scr->clipy1 : ymax;
    if (y0 >= y1 || xmax < 0 || xmin > 319)
        return;
    if (xmin < 0) xmin = 0;
    if (xmax > 319) xmax = 319;
    wx0 = xmin >> 4;
    wx1 = xmax >> 4;
    w = wx1 - wx0 + 1;
    v3_polys_drawn++;
    if (w <= 2 && y1 - y0 <= V3_SMALL) {
        struct v3small a;
        a.pt = pt;
        a.n = n;
        a.y0 = y0;
        a.y1 = y1;
        a.x = wx0 << 4;
        a.xlast = xmax - a.x;
        a.color = color + (w == 2 ? 32 : 0);
        a.planes = scr->planes;
        a.off = muls16(y0, BPR) + wx0 * 2;
        v3_sync();              /* previous polygon */
        PB(7);
        v3_small(&a);
        PE(7);
        return;
    }
    /* polygons alternate between two scratch planes: the edges are marked
     * while the blitter still fills and stamps the previous polygon (the
     * plane used now was cleared by the blits before those) */
    sc_idx ^= 1;
    sc = sc_idx ? scr->scratch2 : scr->scratch;
    PB(5);
    v3_edges(pt, n, y0, y1, sc);
    PE(5);
    {
        u32 off = muls16(y0, BPR) + wx0 * 2;
        PB(6);
        v3_blits(sc + off, sc + muls16(y1 - 1, BPR) + wx1 * 2, scr->planes, off, BPR - 2 * w,
                 ((y1 - y0) << 6) | w, color);
        PE(6);
    }
}

/* ------------------------------------------------------------ polygons */
#define MAXSIDES 16

static int shade_of(int flags, const s16 *nn)
{
    int sh = flags & 0x0c, d;
    if (!sh)
        d = 0;
    else {
        d = (mul16(nn[0], lx) + mul16(nn[1], ly) + mul16(nn[2], lz)) >> 16;
        d = (d >> 5) + 128;
        if (d < 0) d = 0;
        if (d > 255) d = 255;
        d >>= 6 - (sh >> 2);
    }
    if (d < 1) d = 1;
    if (d > 30) d = 30;
    return d;
}

/* object space back face test (same test as the original, done before
 * any vertex is transformed) */
static inline int facing(const struct v3obj *o, const u16 *pd)
{
    const s16 *nn, *v;
    s32 d;
    if ((pd[0] >> 8) & 0x02)
        return 1;
    nn = o->n + pd[2] * 3;
    v = o->v + pd[3] * 3;
    /* full precision: big objects seen nearly edge on (U2A's mother
     * ship) need it, 1/16 units flipped the sign */
    {
        s32 dx = v[0] - cx, dy = v[1] - cy, dz = v[2] - cz;
        if ((u32)(dx + 32768) < 65536 && (u32)(dy + 32768) < 65536 && (u32)(dz + 32768) < 65536)
            d = mul16(nn[0], dx) + mul16(nn[1], dy) + mul16(nn[2], dz);   /* exact */
        else
            d = mul32x16(dx, nn[0]) + mul32x16(dy, nn[1]) + mul32x16(dz, nn[2]);
    }
#ifdef V3_DEBUG_FACING
    V3_DEBUG_FACING(o, pd, d);
#endif
    return d < 0;
}

/* d * t / 256 for 0 <= t <= 256 and |d| < 2^30 */
static inline s32 lerp256(s32 d, s32 t)
{
    return (d >> 8) * t + (((d & 255) * t) >> 8);
}

static void draw_poly(struct v3scene *s, const struct v3obj *o, const u16 *pd)
{
    static s16 pts[2 + MAXSIDES * 4];
    s16 *pt = pts + 2;
    struct v3box box;
    int flags = pd[0] >> 8, n, col;
#ifdef V3_HOOK_POLY
    V3_HOOK_POLY(pd);                     /* host tools */
#endif
    PB(4);
    n = v3_prep(pd, vo, pt, &box);
    if (box.xmax == NEAR) {
        /* clip against the near plane */
        int sides = n, i;
        const u16 *vi = pd + 3;
        n = 0;
        for (i = 0; i < sides; i++) {
            const struct vout *a = &vo[vi[i]], *b = &vo[vi[i + 1 == sides ? 0 : i + 1]];
            int ina = a->z >= ZMIN, inb = b->z >= ZMIN;
            if (ina) {
                pt[n * 2] = a->sx;
                pt[n * 2 + 1] = a->sy;
                n++;
            }
            if (ina != inb) {
                s32 dz = b->z - a->z;
                s32 t = sdiv((ZMIN - a->z) << 8, dz < 0 ? -dz : dz);
                s32 x, y;
                if (dz < 0) t = -t;
                /* dx * t / 256 without overflow: big objects close to the
                 * camera (U2A's mother ship) have dx in the 10^7 range */
                x = a->x + lerp256(b->x - a->x, t);
                y = a->y + lerp256(b->y - a->y, t);
                /* x, y already scaled; ZMIN is a power of two.  Clamp
                 * like the projection does: big walls and floors close
                 * to the camera (U2E's city) would wrap around */
                x = (x >> (9 - SHIFT)) + S->addx;
                y = (y >> (9 - SHIFT)) + S->addy;
                pt[n * 2] = x > 16000 ? 16000 : x < -16000 ? -16000 : x;
                pt[n * 2 + 1] = y > 16000 ? 16000 : y < -16000 ? -16000 : y;
                n++;
            }
        }
        if (n < 3) {
            PE(4);
            return;
        }
        pt[-2] = pt[n * 2 - 2];
        pt[-1] = pt[n * 2 - 1];
        box.xmin = box.ymin = 32767;
        box.xmax = box.ymax = -32768;
        for (i = 0; i < n; i++) {
            int x = pt[i * 2], y = pt[i * 2 + 1];
            if (x < box.xmin) box.xmin = x;
            if (x > box.xmax) box.xmax = x;
            if (y < box.ymin) box.ymin = y;
            if (y > box.ymax) box.ymax = y;
        }
#ifdef V3_DEBUG_CLIP
        V3_DEBUG_CLIP(o, pd, n, pt);
#endif
    }
    if (box.xmax < 0 || box.xmin > 319 || box.ymin >= S->clipy1 || box.ymax <= S->clipy0) {
        PE(4);
        return;
    }
    col = (pd[1] + shade_of((flags & 0x10) ? (flags | 0x0c) : flags, o->n + pd[2] * 3)) & 0xff;
    PE(4);
    v3_fill(S, n, pt, &box, s->colmap[col]);
}

#define MAXVIS 512
static const u16 *vis[MAXVIS];

static void draw_object(struct v3scene *s, const struct v3obj *o)
{
    int best = 0, i, nvis = 0, nv = 0;
    s32 bz = 0x7fffffff;
    const u16 *l;
    PB(1);
    setup_object();
    PE(1);
    if (++stamp == 0) {
        memset(vstamp, 0, sizeof(vstamp));
        stamp = 1;
    }
    PB(2);
    v3_prods(o->c, o->nc, &xf, prods);
    PE(2);
    /* the polygon order whose sort vertex is nearest */
    for (i = 1; i < o->nl; i++) {
        const u16 *vi = o->vi + o->lists[i][0] * 3;
#define PZ(k) (*(const s32 *)((const u8 *)prods + vi[k] + 8))
        s32 z = PZ(0) + PZ(1) + PZ(2);
        if (z < bz) {
            bz = z;
            best = i;
        }
    }
    l = o->lists[best];
    /* cull, then transform only the vertices of visible polygons */
    nv = 0;
    PB(3);
    if ((s16)cx == cx && (s16)cy == cy && (s16)cz == cz && l[1] <= MAXVIS) {
        struct v3cull c;
        c.list = l + 1;
        c.pd = o->pd;
        c.n = o->n;
        c.v = o->v;
        c.vis = vis;
        c.stamps = vstamp;
        c.vlist = vlist;
        c.stamp = stamp;
        c.cx = cx;
        c.cy = cy;
        c.cz = cz;
        nvis = v3_cull(&c);
        nv = c.vlist - vlist;
    } else
        nvis = -1;
    if (nvis < 0) {
        int cnt = l[1];
        const u16 *pp = l + 2;
        nvis = 0;
        while (cnt--) {
            const u16 *pd = o->pd + *pp++;
            if (!facing(o, pd))
                continue;
            if (nvis < MAXVIS)
                vis[nvis++] = pd;
            {
                int k, sides = pd[0] & 0xff;
                for (k = 0; k < sides; k++) {
                    int v = pd[3 + k];
                    if (vstamp[v] != stamp) {
                        vstamp[v] = stamp;
                        vlist[nv++] = v;
                    }
                }
            }
        }
    }
    PE(3);
    PB(2);
    v3_xform(o->vi, vlist, nv, &xf, vo, prods);
    PE(2);
    for (i = 0; i < nvis; i++)
        draw_poly(s, o, vis[i]);
}

void v3_draw_(struct v3scene *s, struct v3screen *scr);
void v3_draw(struct v3scene *s, struct v3screen *scr)
{
#ifdef V3PROF
    {
        static u32 last;
        u32 t = v3_now();
        if (last) psec[8] += t - last;
        last = t;
    }
    PB(0);
    v3_draw_(s, scr);
    k_wait_blitter();
    PE(0);
    {
        /* overlay (benchmark: the part steps the animation by a fixed
         * amount per draw): totals of the first 150 draws in 65536 colour
         * clock units, shown alternately:
         *   tag << 28 | a << 14 | b: 1 interval, draw  2 transform, cull
         *   3 edges, blitter waits  4 object setup, polygon setup  5 draws */
        extern volatile u32 k_dbg_val, k_dbg_phase;
        static u32 tot[9], n;
        int i;
        if (n < 150) {
            n++;
            for (i = 0; i < 9; i++) tot[i] += psec[i];
        }
        memset(psec, 0, sizeof(psec));
#define TV(i) ((tot[i] >> 16) & 0x3fff)
        {
            static const u8 pairs[5][2] = { { 8, 0 }, { 2, 3 }, { 5, 6 }, { 1, 4 }, { 7, 7 } };
            int d = V3PROF > 1 ? (k_frames / 50) % 5 : 0;
            k_dbg_val = (u32)(d + 1) << 28 | (u32)TV(pairs[d][0]) << 14 | TV(pairs[d][1]);
            if (d == 4) k_dbg_val = 0x50000000 | (u32)TV(7) << 14 | n;
        }
    }
#else
    v3_draw_(s, scr);
#endif
}

void v3_draw_(struct v3scene *s, struct v3screen *scr)
{
    static u8 order[V3_MAXINST];
    static s32 dist[V3_MAXINST];
    static struct mat mats[V3_MAXINST];
    int n = 0, a, b;
    PB(1);
    S = scr;
    k_wait_blitter();
    BLTAFWM = 0xffff;
    BLTALWM = 0xffff;
    v3_polys_drawn = 0;
    set_fov(s->fov, 160);
    for (a = 1; a < s->conum; a++) {
        if (!s->on[a])
            continue;
        world(s->r0[0], s->r0[a]);
        mats[a] = W;
        dist[a] = single_z(&s->objs[s->inst[a]], s->objs[s->inst[a]].center);
        if (s->kind == 'C' && (a == 2 || a == 7 || a == 13)) dist[a] = 1000000000;
        if (s->kind == 'R' && a == 14) dist[a] = 1000000000;
        if (s->iflags) {
            if (s->iflags[a] & 1) dist[a] = 1000000000;
            if ((s->iflags[a] & 2) && s->frame > 900 && s->frame < 1100) dist[a] = 1;
        }
        /* insertion sort, far first */
        for (b = n - 1; b >= 0 && dist[a] > dist[order[b]]; b--)
            order[b + 1] = order[b];
        order[b + 1] = a;
        n++;
    }
    PE(1);
    for (a = 0; a < n; a++) {
        int k = order[a];
        W = mats[k];
#ifdef V3_HOOK_POLY
        v3_hook_inst = k;
#endif
        draw_object(s, &s->objs[s->inst[k]]);
    }
    v3_sync();
}
