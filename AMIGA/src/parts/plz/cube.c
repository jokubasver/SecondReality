/*
 * PLZPART second half: the plasma textured cube (VECT.C, PLZFILL.C,
 * SPLINE.ASM), flying along the original's spline; the faces are texture
 * mapped with the waving sine texture.
 *
 * Amiga version: the flight is prepared (gendata.py).  The blitter draws and
 * fills the cube's outlines in bitplanes 2 and 4 (which of the up to three
 * faces), a row for two lines.  Bitplanes 1, 3 and 5 hold the shade from the
 * texture in rows of 3 lines: texels of 8 pixels, the left and right half
 * rounded in opposite ways, and every other row half a texel to the side.
 * Where there is no face all shades are black, so texels may stick out of the
 * outlines and nothing there needs clearing.
 * The CPU copies texels that have their pixels for each plane side by side;
 * the blitter collects the planes from them.  Three pictures and a queue of
 * blits run by the blitter's interrupt keep both busy.
 */
#include "kernel.h"
#include "cube_data.h"

#define LINE0 0x48
#define CROWS 66                        /* rows of texels */
#define NL (CROWS * 3)
#define NF (NL / 2)                     /* rows of the outlines */
#define CTOP (LINE0 + 1)
#define SHADE (40 * CROWS)              /* a plane of texels */
#define SEG 33                          /* rows collected in one blit */
#define PHASES 32

struct face {
    const s16 *l, *r;
    u8 *dst;
    const u8 *tex;
    const s16 *rec;
    s16 rows, width;
};
void cube_tex(u32 *dst, const s16 *wave, const u32 *shade);
void cube_edge(s16 *end, int rows, int x, int u, int v, int dx, int du, int dv, int odd);
void cube_face(const struct face *f);

/* the line drawer of the vector animations (vecasm.S) */
struct va_pt { u32 pos, speed; };
struct va_edge { s16 a, b, planes; };
struct va_scr { u16 row[256]; u32 column[320]; };
u16 *va_edges(const struct va_edge *e, int n, const struct va_pt *p, u16 *list, const struct va_scr *t);
void va_lines(const u16 *list, const u16 *end, u8 *planes);

/* corners, colour */
static const s8 faces[6][5] = {
    {1, 2, 3, 0, 0}, {7, 6, 5, 4, 0}, {0, 4, 5, 1, 1},
    {1, 5, 6, 2, 2}, {2, 6, 7, 3, 1}, {3, 7, 4, 0, 2}};
/* corners and the two faces */
static const u8 cedges[12][4] = {
    {1, 2, 0, 3}, {2, 3, 0, 4}, {3, 0, 0, 5}, {0, 1, 0, 2},
    {7, 6, 1, 4}, {6, 5, 1, 3}, {5, 4, 1, 2}, {4, 7, 1, 5},
    {0, 4, 2, 5}, {1, 5, 2, 3}, {2, 6, 4, 3}, {3, 7, 4, 5}};
/* the texture at a face's corners: columns 64-190, rows 4-60 */
#define TU(u) ((((u) - U0) * 2 + 5) * 512 / 5)
static const s16 txt[4][2] = {
    {TU(64), 4 * 256 + 128}, {TU(190), 4 * 256 + 128},
    {TU(190), 60 * 256 + 128}, {TU(64), 60 * 256 + 128}};

static s16 px[8], py[8];
static s16 edges[2][CROWS][3];
static s16 rec[256];                    /* 32768 / n */
static u8 *tex;

struct rect { s16 x, w, y, h; };        /* words, rows */
static struct { u32 *cop; u16 *col; u8 *shade, *face; struct rect used[2]; } scr[3];
static u8 *chunky[2];

static inline s16 divs16(s32 a, s16 b)
{
    __asm__("divs.w %1,%0" : "+d"(a) : "d"(b) : "cc");
    return a;
}

/* ------------------------------------------------ blits in the background */
struct blit { u16 con0, con1, mask, c; u32 a, b, d; u16 amod, bmod, dmod, size; s16 ready, after; };
static struct blit collect[2][3][2][3]; /* chunky, buffer, part of the rows, plane */
#define NBLIT 32
static struct blit *q[NBLIT];
static struct blit other[3][5];         /* by buffer: fill, clear, ready */
static volatile u16 q_head, q_tail;
static volatile u8 q_busy, stalled;
static volatile s16 n_set, n_shown;     /* pictures handed to the copper, on the screen */
static volatile u8 late;

static void blit_next(void)
{
    while (q_head != q_tail) {
        struct blit *b = q[q_tail & (NBLIT - 1)];
        if (b->after > n_shown) {       /* an older picture is still in there */
            stalled = 1;
            return;
        }
        q_tail++;
        if (b->ready >= 0) {
            /* in a blank that has begun the copper has the old list */
            late = (INTREQR & INTF_VERTB) != 0;
            k_set_copper(scr[b - other[0] < 5 ? 0 : b - other[1] < 5 ? 1 : 2].cop);
            n_set = b->ready;
            continue;
        }
        BLTCON0 = b->con0;
        BLTCON1 = b->con1;
        BLTAFWM = b->mask;
        BLTALWM = b->mask;
        BLTCDAT = b->c;
        BLTAPT = b->a;
        BLTBPT = b->b;
        BLTDPT = b->d;
        BLTAMOD = b->amod;
        BLTBMOD = b->bmod;
        BLTDMOD = b->dmod;
        BLTSIZE = b->size;
        return;
    }
    q_busy = 0;
}

static void blit_done(void)
{
    /* (a late request of the last line must not start the next one) */
    if (q_busy && !stalled && !(DMACONR & DMAF_BLTDONE))
        blit_next();
}

static void vbl(void)
{
    if (late) {
        late = 0;
        return;
    }
    if (n_shown == n_set)
        return;
#ifdef FPSSTAT
    {
        static u32 last;
        k_stat(k_frames - last);
        last = k_frames;
    }
#endif
    n_shown = n_set;
    if (stalled) {
        stalled = 0;
        blit_next();
    }
}

static inline void put(struct blit *b)
{
    q[q_head++ & (NBLIT - 1)] = b;
}

/* A row of texels is longs with the pixels of planes 1, 5, 3, -: the words
 * of a plane are the bytes of two of them.  d = a & mask | the other half of
 * b, shifted; back: from the end, which shifts to the left */
static void merge(struct blit *t, u32 a, u32 b, u32 d, int back)
{
    int n = SEG * 20;
    t->ready = -1;
    t->after = -32768;
    t->con0 = 0x0df8;
    t->con1 = 8 << 12 | back;
    t->mask = back ? 0x00ff : 0xff00;
    t->c = ~t->mask;
    if (back) {
        a += n * 8 - 8;
        b += n * 8 - 8;
        d += n * 2 - 2;
    }
    t->a = a;
    t->b = b;
    t->d = d;
    t->amod = t->bmod = 6;
    t->dmod = 0;
    t->size = n << 6 | 1;
}

static void make_blits(void)
{
    int i, b, p;
    for (b = 0; b < 3; b++) {
        for (i = 0; i < 2; i++)
            for (p = 0; p < 2; p++) {
                struct blit *t = collect[i][b][p];
                u32 c = (u32)chunky[i] + p * SEG * 160, d = (u32)scr[b].shade + p * SEG * 40;
                merge(t, c, c + 4, d, 0);
                merge(t + 1, c + 2, c + 6, d + SHADE, 0);
                merge(t + 2, c + 4, c, d + 2 * SHADE, 2);
            }
        for (i = 0; i < 5; i++) {
            struct blit *t = &other[b][i];
            t->ready = t->after = -32768;
            t->mask = 0xffff;
            t->con0 = i < 2 ? 0x09f0 : 0x0100;
            t->con1 = i < 2 ? 0x0012 : 0;       /* exclusive fill, backwards */
        }
    }
}

/* picture n is drawn: fill, collect the planes of rows r0..r1 - 1, show it,
 * clear the outlines of the next one's buffer */
static void finish(int n, int b, const struct rect *box, int r0, int r1)
{
    int i, p;
    struct blit *t = other[b];
    for (i = 0; i < 2; i++, box++, t++) {
        u32 a;
        scr[b].used[i] = *box;
        if (box->h <= 0) continue;
        a = (u32)scr[b].face + mulu16(box->y, 80) + i * 40 + box->x * 2;
        t[2].d = a;                             /* (to clear it later) */
        t[2].dmod = t->amod = t->dmod = 80 - 2 * box->w;
        t[2].size = t->size = box->h << 6 | box->w;
        t->a = t->d = a + mulu16(box->h - 1, 80) + box->w * 2 - 2;
        put(t);
    }
    for (i = 0; i < 2; i++)
        if (r0 < (i + 1) * SEG && r1 > i * SEG)
            for (p = 0; p < 3; p++)
                put(&collect[n & 1][b][i][p]);
    t = &other[b][4];
    t->ready = n;
    put(t);
    b = b == 2 ? 0 : b + 1;
    for (i = 0; i < 2; i++)
        if (scr[b].used[i].h > 0) {
            t = &other[b][2 + i];
            t->after = n - 1;
            put(t);
        }
    INTREQ = INTF_BLIT;
    INTREQ = INTF_BLIT;
    INTENA = INTF_SETCLR | INTF_BLIT;
    k_set_ipl(3);
    if (!q_busy) {
        q_busy = 1;
        stalled = 0;
        blit_next();
    }
    k_set_ipl(0);
}

static void wait_queue(void)
{
    while (q_busy)
        ;
    INTENA = INTF_BLIT;
    k_wait_blitter();
}

/* --------------------------------------------------------------- geometry */
/* the corners at field f of the flight; returns the faces' light */
static const u8 *corners(int f)
{
    const s16 *a, *b;
    int i;
    s16 t = f % KEYSTEP;
    f /= KEYSTEP;
    if (f > NKEYS - 2) f = NKEYS - 2;
    a = flight + f * 19;
    b = a + 19;
    for (i = 0; i < 8; i++) {
        px[i] = a[0] + muls16(b[0] - a[0], t) / KEYSTEP;
        py[i] = a[1] + muls16(b[1] - a[1], t) / KEYSTEP;
        a += 2;
        b += 2;
    }
    return (const u8 *)a;
}

/* first row (of 3 lines) whose middle line is at y or below */
static inline int row_at(int y)
{
    return (int)(mulu16(y + 1 + 600, 21846) >> 16) - 200;
}

/* the texels of a face */
static int poly(const s8 *f, u8 *to, const u8 *tx0, int *top)
{
    static struct face c;
    int i, r0 = CROWS, r1 = 0, w = 0;
    for (i = 0; i < 4; i++) {
        int s = i, d = (i + 1) & 3, right = 1, n, a, b;
        s16 dy, t, dx, du, dv, x, u, v, sx = 0, su = 0, sv = 0;
        if (py[f[s]] == py[f[d]]) continue;
        if (py[f[s]] > py[f[d]]) {
            right = 0;                  /* (all faces turn the same way) */
            s = d;
            d = i;
        }
        a = row_at(py[f[s]]);
        b = row_at(py[f[d]]);
        if (a < 0) a = 0;
        if (b > CROWS) b = CROWS;
        n = b - a;
        if (n <= 0) continue;
        if (a < r0) r0 = a;
        if (b > r1) r1 = b;
        dy = py[f[d]] - py[f[s]];
        t = 3 * b - 2 - py[f[s]];       /* from the corner to the last row */
        dx = px[f[d]] - px[f[s]];
        du = txt[d][0] - txt[s][0];
        dv = txt[d][1] - txt[s][1];
        x = px[f[s]] * 32 + divs16(muls16(t, dx) << 5, dy);
        u = txt[s][0];
        v = txt[s][1];
        if (du) u += divs16(muls16(t, du), dy);
        if (dv) v += divs16(muls16(t, dv), dy);
        if (dy >= 4) {
            sx = divs16(muls16(dx, 96), dy);
            if (du) su = divs16(muls16(du, 3), dy);
            if (dv) sv = divs16(muls16(dv, 3), dy);
        }
        cube_edge(edges[right][b], n, x, u, v, sx, su, sv, (b - 1) & 1);
    }
    if (r1 <= r0) return 0;
    /* the widest row is next to a corner */
    for (i = 0; i < 4; i++) {
        int k, r = row_at(py[f[i]]);
        for (k = 0; k < 2; k++, r--) {
            int e = r < r0 ? r0 : r >= r1 ? r1 - 1 : r, n;
            n = (u16)(edges[1][e][0] - edges[0][e][0]) >> 8;
            if (n < 200 && n > w) w = n;
        }
    }
    w += 3;
    c.l = edges[0][r0];
    c.r = edges[1][r0];
    c.dst = to + r0 * 160;
    c.tex = tx0;
    c.rec = rec;
    c.rows = r1 - r0;
    c.width = w > 76 ? 76 : w;
    cube_face(&c);
    *top = r0;
    return r1;
}

/* ---------------------------------------------------------------- outlines */
static struct va_pt lpt[64];
static struct va_edge ledge[32];
static int nl;

static void segment(int x0, int y0, int x1, int y1, int planes)
{
    if (y0 >= y1) return;
    lpt[2 * nl].pos = (u32)x0 << 23 | (u32)y0 << 8;
    lpt[2 * nl + 1].pos = (u32)x1 << 23 | (u32)y1 << 8;
    ledge[nl].a = nl * 16;
    ledge[nl].b = nl * 16 + 8;
    ledge[nl].planes = planes;
    nl++;
}

/* a line going down, cut to the screen: what is right of it goes along the
 * border, so every row keeps its dot (the fill starts there; on the left it
 * ends with the row anyway) */
static void line(int x0, int y0, int x1, int y1, int planes)
{
    s16 dx = x1 - x0, dy = y1 - y0;
    int xa = x0, xb = x1, ya = y0, yb = y1, y;
    if (y1 <= 0 || y0 >= NF || dy == 0) return;
    if (y0 < 0) {
        xa = x0 + divs16(muls16(-y0, dx), dy);
        ya = 0;
    }
    if (y1 > NF) {
        xb = x0 + divs16(muls16(NF - y0, dx), dy);
        yb = NF;
    }
#define CUT(x) (y0 + divs16(muls16((x) - x0, dy), dx))
    if (dx < 0) {
        if (xa > 319) {
            y = xb > 319 ? yb : CUT(319);
            if (y > yb) y = yb;
            if (y < ya) y = ya;
            segment(319, ya, 319, y, planes);
            xa = 319;
            ya = y;
        }
        if (xb < 0) {
            y = xa < 0 ? ya : CUT(0);
            if (y > yb) y = yb;
            if (y < ya) y = ya;
            xb = 0;
            yb = y;
        }
    } else {
        if (xa < 0) {
            y = xb < 0 ? yb : CUT(0);
            if (y > yb) y = yb;
            if (y < ya) y = ya;
            xa = 0;
            ya = y;
        }
        if (xb > 319) {
            y = xa > 319 ? ya : CUT(319);
            if (y > yb) y = yb;
            if (y < ya) y = ya;
            segment(319, y, 319, yb, planes);
            xb = 319;
            yb = y;
        }
    }
    segment(xa, ya, xb, yb, planes);
}

/* the borders of the areas of planes 2 and 4 */
static void outlines(const u8 *code, u8 *buf, const struct va_scr *sc)
{
    static u16 list[32 * 8];
    u16 *end;
    int i;
    nl = 0;
    for (i = 0; i < 12; i++) {
        const u8 *e = cedges[i];
        int p = code[e[2]] ^ code[e[3]], a = e[0], b = e[1];
        if (!p) continue;
        if (py[a] > py[b]) a = e[1], b = e[0];
        line(px[a], py[a] >> 1, px[b], py[b] >> 1, p);
    }
    if (!nl) return;
    end = va_edges(ledge, nl, lpt, list, sc);
    BLTAFWM = 0xffff;
    BLTALWM = 0xffff;
    BLTADAT = 0x8000;
    BLTBDAT = 0xffff;
    BLTCMOD = 80;
    BLTDMOD = 80;
    BLTAPT = 0;
    va_lines(list, end, buf);
}

#ifdef CUBEPROF
/* per picture: field, then the screen lines each step took */
static u16 *prof;
static u32 prof_t;
static u32 prof_now(void)
{
    u32 f; u16 v, h;
    do { f = k_frames; v = VPOSR & 1; h = VHPOSR >> 8; } while (f != k_frames);
    return f * 313 + (v << 8 | h);
}
static void mark(int n, int i)
{
    u32 t = prof_now();
    if (!prof) { prof = k_alloc(1000 * 16 + 16); ((u32 *)prof)[0] = 0x50524f46; ((u32 *)prof)[1] = 0x43554245; prof += 8; }
    if (n < 1000) prof[n * 8 + i] = i ? t - prof_t : k_frames;
    prof_t = t;
}
#else
#define mark(n, i)
#endif

static void make_texture(void)
{
    int p, y;
    for (p = 0; p < PHASES; p++)
        for (y = 0; y < 64; y++)
            cube_tex((u32 *)(tex + (p >> 1) * 16384 + (p & 1) * 128 + y * 256),
                     kwave + U0 + kdist[(y + 2 * p + 1) & 127], kshade + KS0 + y * 4);
}

void cube_main(void)
{
    static struct va_scr sc;
    static u8 cidx[4][8];               /* colour of face colour and level */
    u32 *c;
    int i, j, r, n, b, lastplus = -32;
    u32 t0;
    for (i = 0; i < 3; i++) {
        scr[i].shade = k_alloc(3 * SHADE);
        scr[i].face = k_alloc(80 * NF);
        scr[i].used[0].h = scr[i].used[1].h = 0;
        c = scr[i].cop = k_alloc((64 + CROWS * 15) * 4);
        *c++ = CMOVE(R_DIWSTRT, 0x2c85);     /* hides the ragged left edge */
        *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
        *c++ = CMOVE(R_DDFSTRT, 0x0038);
        *c++ = CMOVE(R_DDFSTOP, 0x00d0);
        *c++ = CMOVE(R_BPL1MOD, 0);
        *c++ = CMOVE(R_BPL2MOD, 40);
        *c++ = CMOVE(R_BPLCON1, 0);
        *c++ = CMOVE(R_BPLCON2, 0);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        scr[i].col = (u16 *)c + 1;
        for (j = 0; j < 32; j++)
            *c++ = CMOVE(R_COLOR00 + j * 2, 0);
        for (j = 0; j < 5; j++) {
            u32 a = j & 1 ? (u32)scr[i].face + (j >> 1) * 40 : (u32)scr[i].shade + (j >> 1) * SHADE;
            *c++ = CMOVE(R_BPL1PTH + j * 4, a >> 16);
            *c++ = CMOVE(R_BPL1PTH + j * 4 + 2, a & 0xffff);
        }
        *c++ = CWAIT(CTOP, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x5200);
        for (r = 0; r < NL; r++) {
            int l = CTOP + r;
            if (l == 256) *c++ = CWAIT_PAL;
            *c++ = CWAIT(l & 0xff, 0x07);
            if (r % 3 == 0) *c++ = CMOVE(R_BPLCON1, (r / 3 & 1) ? 0x04 : 0);
            if (r % 3 != 1) *c++ = CMOVE(R_BPL1MOD, (r % 3) == 2 ? 0 : -40);
            *c++ = CMOVE(R_BPL2MOD, r & 1 ? 40 : -40);
        }
        *c++ = CWAIT((CTOP + NL) & 0xff, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CEND;
    }
    for (i = 0; i < 2; i++) {
        chunky[i] = k_alloc(160 * CROWS);
    }
    make_blits();
    rec[1] = 32767;
    for (i = 2; i < 256; i++)
        rec[i] = 32768 / i;
    for (i = 0; i < 256; i++)
        sc.row[i] = i * 80;
    for (i = 0; i < 320; i++)
        sc.column[i] = (u32)((i & 15) << 12 | 0x0b4a) << 16 | (i >> 4) * 2;
    for (i = 1; i < 4; i++)
        for (j = 0; j < 8; j++)
            cidx[i][j] = (i & 1) << 1 | (i >> 1) << 3 | (j & 1) | (j >> 1 & 1) << 2 | (j >> 2) << 4;
    tex = k_alloc(PHASES * 8192);
    make_texture();
    n_set = n_shown = -1;
    q_head = q_tail = q_busy = 0;
    k_blit_hook = blit_done;
    k_vbl_hook = vbl;
    while (!k_exit() && k_mus_plus() < 13 && !k_mus_after(68, 13))
        k_waitvbl();
    t0 = k_frames;
    for (n = b = 0;; n++, b = b == 2 ? 0 : b + 1) {
        int frames, a, r0 = CROWS, r1 = 0, nf = 0;
        const u8 *tx0, *light;
        struct rect box[2], fbox[3];
        u8 code[6], seen[3];
        /* until the picture before the last one is on the screen */
        mark(n, 0);
        while (n_shown < n - 2)
            ;
        mark(n, 1);
        frames = k_frames - t0;
        a = k_mus_plus();
        if (k_exit() || (a >= -4 && a < 0)) break;
        /* a slow frame may step over the window: the marker passed */
        if (lastplus < 0 && lastplus > -32 && a >= 0) break;
        lastplus = a;
        light = corners(frames);
        /* the texture's waves at this moment */
        i = (frames * 7 / 5 & 63) >> 1;
        tx0 = tex + (i >> 1) * 16384 + (i & 1) * 128;
        mark(n, 2);
        for (i = 0; i < 6; i++) {
            const s8 *f = faces[i];
            int e;
            code[i] = 0;
            if (!light[i]) continue;                    /* looks away */
            {
                /* its area on the screen */
                int x0 = px[f[0]], x1 = x0, y0 = py[f[0]], y1 = y0;
                for (e = 1; e < 4; e++) {
                    int x = px[f[e]], y = py[f[e]];
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
                if (x0 < 0) x0 = 0;
                if (x1 > 319) x1 = 319;
                if (y0 < 0) y0 = 0;
                if (y1 > NL) y1 = NL;
                if (x1 < x0 || y1 <= y0) continue;
                fbox[nf].x = x0;
                fbox[nf].w = x1;
                fbox[nf].y = y0;
                fbox[nf].h = y1;
            }
            seen[nf++] = i;
            if (nf == 3) break;
        }
        /* Plane 2 is where any face is or, with three, the first two; plane 4
         * is where the second one is, the smaller, or the last two: colours
         * 1, 3, 2 */
        if (nf == 2 && muls16(fbox[1].w - fbox[1].x, fbox[1].h - fbox[1].y) >
                       muls16(fbox[0].w - fbox[0].x, fbox[0].h - fbox[0].y)) {
            struct rect t = fbox[0];
            i = seen[0];
            seen[0] = seen[1];
            seen[1] = i;
            fbox[0] = fbox[1];
            fbox[1] = t;
        }
        for (i = 0; i < 2; i++) {
            struct rect *u = &box[i];
            if (i >= nf) {
                u->h = 0;
                continue;
            }
            *u = fbox[i];
            if (i + 1 < nf) {
                const struct rect *v = &fbox[i + 1];
                if (v->x < u->x) u->x = v->x;
                if (v->w > u->w) u->w = v->w;
                if (v->y < u->y) u->y = v->y;
                if (v->h > u->h) u->h = v->h;
            }
            u->y >>= 1;
            u->h = (u->h >> 1) - u->y;
            u->x >>= 4;
            u->w = (u->w >> 4) - u->x + 1;
        }
        for (i = 0; i < nf; i++) {
            const s8 *f = faces[seen[i]];
            const u16 *k = kcol + (f[4] * 65 + light[seen[i]] - 1) * 8;
            int l, e;
            code[seen[i]] = i == 0 ? 1 : 4 - i;
            for (e = 0; e < 8; e++)
                scr[b].col[cidx[code[seen[i]]][e] * 2] = k[e];
            e = poly(f, chunky[n & 1], tx0, &l);
            if (e) {
                if (l < r0) r0 = l;
                if (e > r1) r1 = e;
            }
        }
        mark(n, 3);
        wait_queue();
        mark(n, 4);
        if (nf)
            outlines(code, scr[b].face, &sc);
        mark(n, 5);
        finish(n, b, box, r0, r1);
        mark(n, 6);
    }
    wait_queue();
    k_vbl_hook = 0;
    k_blit_hook = 0;
    k_set_copper(k_empty_copper);
    k_waitvbl();
}
