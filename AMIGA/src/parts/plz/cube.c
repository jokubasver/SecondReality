/*
 * PLZPART second half: the plasma textured cube (VECT.C, PLZFILL.C,
 * SPLINE.ASM), flying along the original's spline; the faces are texture
 * mapped with the waving sine texture.
 *
 * Amiga version: the flight is prepared (gendata.py).  The blitter draws and
 * fills the cube's outlines in bitplanes 2 and 4 (which of the up to three
 * faces).  Bitplanes 1, 3 and 5 hold the shade from the texture: texels of 8
 * pixels, the left and right half rounded in opposite ways, and every other
 * row half a texel to the side.  Both have rows of 3 lines.
 * Where there is no face all shades are black, so texels may stick out of the
 * outlines and nothing there needs clearing.  Where two faces meet, the texel
 * is put together from both.
 * The CPU copies texels that have their pixels for each plane side by side;
 * the blitter collects the planes from them.  Three pictures and a queue of
 * blits run by the blitter's interrupt keep both busy.
 */
#include "kernel.h"
#include "../../common/blitq.h"
#include "../../common/valine.h"
#include "cube_data.h"

#define LINE0 0x48
#define CROWS 66                        /* rows of texels */
#define NL (CROWS * 3)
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
void cube_edge(s16 *end, int rows, s32 x, int u, int v, s32 dx, int du, int dv, int odd);
void cube_face(const struct face *f);
void cube_seam(u8 *to, int rows, u32 x, s32 dx, int odd, const u32 *masks);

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

static struct { u32 *cop; u16 *col; u8 *shade, *face; struct rect used[2]; } scr[3];
static u8 *chunky[2];

/* ------------------------------------------------ blits in the background */
static struct blit collect[2][3][2][3]; /* chunky, buffer, part of the rows, plane */
static struct blit other[3][5];         /* by buffer: fill, clear, ready */

/* A row of texels is longs with the pixels of planes 1, 5, 3, -: the words
 * of a plane are the bytes of two of them.  d = a & mask | the other half of
 * b, shifted; back: from the end, which shifts to the left */
static void merge(struct blit *t, u32 a, u32 b, u32 d, int back)
{
    int n = SEG * 20;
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
        other[b][4].cop = scr[b].cop;
        other[b][4].after = -32768;
    }
}

/* picture n is drawn: fill, collect the planes of rows r0..r1 - 1, show it,
 * clear the outlines of the next one's buffer */
static void finish(int n, int b, const struct rect *box, int r0, int r1)
{
    int i, p;
    struct blit *t = other[b];
    for (i = 0; i < 2; i++, box++, t++) {
        scr[b].used[i] = *box;
        if (box->h <= 0) continue;
        bq_area(t, t + 2, (u32)scr[b].face + i * 40, 80, box);
        bq_put(t);
    }
    for (i = 0; i < 2; i++)
        if (r0 < (i + 1) * SEG && r1 > i * SEG)
            for (p = 0; p < 3; p++)
                bq_put(&collect[n & 1][b][i][p]);
    t = &other[b][4];
    t->n = n;
    bq_put(t);
    b = b == 2 ? 0 : b + 1;
    for (i = 0; i < 2; i++)
        if (scr[b].used[i].h > 0) {
            t = &other[b][2 + i];
            t->after = n - 1;
            bq_put(t);
        }
    bq_go();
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

/* The cube's edges by row, the same for the outlines, the texels of both
 * faces and the seams between them: x is on the middle lines, moves exactly as
 * the blitter's line does and belongs to what is left of it. */
static struct edge {
    s8 used, up;                        /* up: from corner 1 to corner 0 */
    s16 lo, hi;                         /* rows */
    s16 row;                            /* here it is at x (16.16) */
    s32 x, step;
} ed[12];
static s8 faceedge[6][4];
static struct va_pt vpt[36 * 2];
static struct va_edge vedge[36];

/* n / d, 16.16 */
static s32 fdiv(s32 n, s16 d)
{
    s16 q = va_div(n, d), r = n - muls16(q, d);
    return ((s32)q << 16) + ((s32)va_div((s32)r << 15, d) << 1);
}

/* a line from row to row, on the screen; in e, how it runs */
static void line(struct edge *e, int x0, int y0, int x1, int y1, int planes)
{
    s16 dx = x1 - x0, dy = y1 - y0;
    if (e) {
        e->row = y0;
        e->step = fdiv(dx, dy);
        /* halves are rounded up if it goes down more than sideways, else a
         * row's dot is its first one; the other way round to the left */
        e->x = ((s32)x0 << 16) + (dx >= dy ? 0xff00 : dx > 0 ? 0x8100 : dx > -dy ? 0x7f00 : 0x0080);
    }
    if (planes) va_segment(x0, y0, x1, y1, planes);
}

/* works out the edges and the lines for the outlines */
static void find_edges(const u8 *code)
{
    int i, a, b, c, d, p;
    va_cpt = vpt;
    va_coff = 0;
    va_ce = vedge;
    for (i = 0; i < 12; i++) {
        struct edge *e = &ed[i];
        const u8 *ce = cedges[i];
        s16 dx, dy, t, x0, x1;
        s32 x, step;
        e->used = 0;
        if (!code[ce[2]] && !code[ce[3]]) continue;
        c = ce[0];
        d = ce[1];
        e->up = py[c] > py[d];
        if (e->up) {
            c = d;
            d = ce[0];
        }
        a = row_at(py[c]);
        b = row_at(py[d]);
        if (a < 0) a = 0;
        if (b > CROWS) b = CROWS;
        if (a >= b) continue;
        e->used = 1;
        e->lo = a;
        e->hi = b;
        p = code[ce[2]] ^ code[ce[3]];
        dx = px[d] - px[c];
        dy = py[d] - py[c];
        t = 3 * a + 1 - py[c];
        x0 = px[c] + va_div(muls16(t, dx), dy);
        if (b - a == 1) {
            e->row = a;
            e->x = (s32)x0 << 16;
            e->step = 0;
            if (x0 > 319) x0 = 319;
            if (p && x0 >= 0) va_segment(x0, a, x0, b, p);
            continue;
        }
        x1 = px[c] + va_div(muls16(t + 3 * (b - a), dx), dy);
        if ((u16)x0 < 320 && (u16)x1 < 320) {
            line(e, x0, a, x1, b, p);
            continue;
        }
        /* The rows on the screen; what is right of it goes along the border,
         * so every row keeps its dot: the fill starts there (on the left it
         * ends with the row anyway) */
        e->row = a;
        e->step = step = fdiv(3 * dx, dy);
        e->x = x = ((s32)px[c] << 16) + fdiv(muls16(t, dx), dy);
#define RIGHT ((s32)320 << 16)
        if (dx > 0) {
            while (a < b && x < 0) x += step, a++;
        } else {
            while (a < b && x >= RIGHT) x += step, a++;
            if (p) va_segment(319, e->lo, 319, a, p);
        }
        if (x >= RIGHT && p) va_segment(319, a, 319, b, p);
        if (a == b || x < 0 || x >= RIGHT) continue;
        x0 = x >> 16;                   /* first and last one on it */
        t = a;
        do x1 = x >> 16, x += step, a++;
        while (a < b && x >= 0 && x < RIGHT);
        if (a - 1 > t) line(e, x0, t, x1, a - 1, p);
        if (!p) continue;
        va_segment(x1, a - 1, x1, a, p);
        if (x >= RIGHT) va_segment(319, a, 319, b, p);
    }
}

/* an edge's x in a row */
static s32 edge_x(const struct edge *e, int row)
{
    s16 n = row - e->row, m = n < 0 ? -n : n;
    u32 f = mulu16(m, e->step & 0xffff);
    return e->x + (muls16(n, e->step >> 16) << 16) + (n < 0 ? -f : f);
}

/* the texels of a face */
static int poly(int face, u8 *to, const u8 *tx0, int *top)
{
    static struct face c;
    const s8 *f = faces[face];
    int i, r0 = CROWS, r1 = 0, w = 0;
    for (i = 0; i < 4; i++) {
        const struct edge *e = &ed[faceedge[face][i]];
        int s = i, d = (i + 1) & 3, right = 1, a, b;
        s16 dy, t, du, dv, u, v, su = 0, sv = 0;
        if (!e->used) continue;
        if (py[f[s]] > py[f[d]]) {
            right = 0;                  /* (all faces turn the same way) */
            s = d;
            d = i;
        }
        a = e->lo;
        b = e->hi;
        if (a < r0) r0 = a;
        if (b > r1) r1 = b;
        dy = py[f[d]] - py[f[s]];
        t = 3 * b - 2 - py[f[s]];       /* from the corner to the last row */
        du = txt[d][0] - txt[s][0];
        dv = txt[d][1] - txt[s][1];
        u = txt[s][0];
        v = txt[s][1];
        if (du) u += va_div(muls16(t, du), dy);
        if (dv) v += va_div(muls16(t, dv), dy);
        if (dy >= 4) {
            if (du) su = va_div(muls16(du, 3), dy);
            if (dv) sv = va_div(muls16(dv, 3), dy);
        }
        cube_edge(edges[right][b], b - a, edge_x(e, b - 1) << 5, u, v,
                  e->step << 5, su, sv, (b - 1) & 1);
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

/* The texels on the edge between two faces have the one drawn last on both
 * sides: the other's part comes from its next texel. */
static u32 masks[2][8];                 /* pixels up to n; the others */

static void seams(const u8 *order, u8 *to)
{
    int i, k;
    for (i = 0; i < 12; i++) {
        const u8 *ce = cedges[i];
        const struct edge *e = &ed[i];
        int c, left;
        if (!e->used || !order[ce[2]] || !order[ce[3]]) continue;
        c = order[ce[2]] > order[ce[3]] ? ce[2] : ce[3];
        for (k = 0; faceedge[c][k] != i; k++) ;
        /* it is a left edge if it goes up on the way around the face */
        left = (faces[c][k] == ce[0]) == e->up;
        cube_seam(to + e->lo * 160 + left * 4, e->hi - e->lo, edge_x(e, e->lo),
                  e->step, e->lo & 1, masks[!left]);
    }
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
        scr[i].face = k_alloc(80 * CROWS);
        scr[i].used[0].h = scr[i].used[1].h = 0;
        c = scr[i].cop = k_alloc((64 + CROWS * 8) * 4);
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
        for (r = 0; r < CROWS; r++) {
            int l = CTOP + 3 * r;
            if (l == 256) *c++ = CWAIT_PAL;     /* (r = 61) */
            *c++ = CWAIT(l & 0xff, 0x07);
            *c++ = CMOVE(R_BPLCON1, r & 1 ? 0x04 : 0);
            *c++ = CMOVE(R_BPL1MOD, -40);
            *c++ = CMOVE(R_BPL2MOD, -40);
            *c++ = CWAIT((l + 2) & 0xff, 0x07);
            *c++ = CMOVE(R_BPL1MOD, 0);
            *c++ = CMOVE(R_BPL2MOD, 40);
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
    va_screen(&sc, 80, 0);
    for (i = 1; i < 4; i++)
        for (j = 0; j < 8; j++)
            cidx[i][j] = (i & 1) << 1 | (i >> 1) << 3 | (j & 1) | (j >> 1 & 1) << 2 | (j >> 2) << 4;
    for (i = 0; i < 8; i++) {
        masks[0][i] = (0xff00 >> (i + 1) & 0xff) * 0x01010100;
        masks[1][i] = ~masks[0][i];
    }
    for (i = 0; i < 6; i++)
        for (j = 0; j < 4; j++)
            for (r = 0; r < 12; r++)
                if ((cedges[r][2] == i || cedges[r][3] == i) &&
                    (cedges[r][0] == faces[i][j] || cedges[r][1] == faces[i][j]) &&
                    (cedges[r][0] == faces[i][(j + 1) & 3] || cedges[r][1] == faces[i][(j + 1) & 3]))
                    faceedge[i][j] = r;
    tex = k_alloc(PHASES * 8192);
    make_texture();
    bq_start();
    while (!k_exit() && k_mus_plus() < 13 && !k_mus_after(68, 13))
        k_waitvbl();
    t0 = k_frames;
    for (n = b = 0;; n++, b = b == 2 ? 0 : b + 1) {
        int frames, a, r0 = CROWS, r1 = 0, nf = 0;
        const u8 *tx0, *light;
        struct rect box[2], fbox[3];
        u8 code[6], order[6], seen[3];
        /* until the picture before the last one is on the screen */
        mark(n, 0);
        while (bq_shown < n - 2)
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
            order[i] = 0;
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
            u->y = row_at(u->y);
            u->h = row_at(u->h) - u->y;
            u->x >>= 4;
            u->w = (u->w >> 4) - u->x + 1;
        }
        for (i = 0; i < nf; i++) {
            code[seen[i]] = i == 0 ? 1 : 4 - i;
            order[seen[i]] = i + 1;
        }
        find_edges(code);
        for (i = 0; i < nf; i++) {
            const u16 *k = kcol + (faces[seen[i]][4] * 65 + light[seen[i]] - 1) * 8;
            int l, e;
            for (e = 0; e < 8; e++)
                scr[b].col[cidx[code[seen[i]]][e] * 2] = k[e];
            e = poly(seen[i], chunky[n & 1], tx0, &l);
            if (e) {
                if (l < r0) r0 = l;
                if (e > r1) r1 = e;
            }
        }
        if (nf > 1) seams(order, chunky[n & 1]);
        mark(n, 3);
        bq_wait();
        mark(n, 4);
        if (va_ce > vedge) {
            va_setup(80);
            va_draw(vedge, va_ce - vedge, vpt, scr[b].face, &sc);
        }
        mark(n, 5);
        finish(n, b, box, r0, r1);
        mark(n, 6);
    }
    bq_stop();
    k_set_copper(k_empty_copper);
    k_waitvbl();
}
