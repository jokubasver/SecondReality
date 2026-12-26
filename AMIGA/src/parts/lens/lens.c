/*
 * LNS&ZOOM - the picture is revealed, a glass lens bounces over it, then
 * the picture turns into a rotozoomer (LENS/MAIN.C, ASM.ASM).
 *
 * Amiga version:
 *  - picture in 16 colours, the lens tint adds plane 5 (colours 16..31)
 *  - the lens is drawn in 2x2 pixel cells: chunky gather + movep C2P into a
 *    word interleaved buffer, blitter de-interleave, then a cookie cut with
 *    the 1x1 lens mask (two blits per plane for the line doubling), 25 fps
 *  - the zoomer has 80 x 40 cells of 4 x 5 pixels, every other row half a
 *    cell to the right.  The CPU copies texels that are already in the form
 *    the blitter can collect the planes from (a queue of blits run by its
 *    interrupt), with offsets that are patched into the code: 50 fps.  From
 *    further away it uses smaller, averaged textures.
 */
#include "kernel.h"
#include "../../common/blitq.h"
#include "lens_data.h"

#define BPR 48                  /* lens screen: 2 word margin on each side */
#define PL (BPR * 200)
#define LINE0 0x48
#ifndef ZLINES
#define ZLINES 5               /* zoomer: 80 x 40 cells of 4 x 5 pixels (4 x 4 would be 45 fps) */
#endif
#define ZROWS (200 / ZLINES)
#define ZTOP LINE0
#define ZPL (40 * ZROWS)

void lens_run(const u8 *src, const u16 *code, const u16 *rows, const u8 *tab, u8 *tmp, int nrows);
struct zoom_rows {
    u32 u, v;
    s32 du1, dv1, du2, dv2;
    const u16 *tex;
    u16 umask, vmask, shift;
};
void zoom_patch(u32 u, u32 v, u32 du, u32 dv, int umask, int vmask);
void zoom_rows(const struct zoom_rows *z, u16 *to, int rows);
void zoom_texels(const u8 *from, u16 *to, const u16 *tab, int n);

static u32 ltab[3][64];                 /* one for each zone of the lens */
static u8 *scr[2];
static u32 *cop[2];
static u16 *colp[2];
static u8 *ltmp, *lplan;
static struct { s16 lx, ly, r0, r1; } old[2];

static void mk_tabs(void)
{
    int j, c, p, g;
    for (g = 0; g < 3; g++)
        for (j = 0; j < 4; j++)
            for (c = 0; c < 16; c++) {
                u32 l = 0;
                for (p = 0; p < 4; p++)
                    if (lensmap[g * 16 + c] & (1 << p))
                        l |= (u32)(0xc0 >> (2 * j)) << (24 - 8 * p);
                ltab[g][j * 16 + c] = l;
            }
}

/* The zoomer's textures: level l has (256 >> l) texels per row, words, and
 * enough rows around it to look ZSPAN rows up and down from everywhere in
 * it.  (A row goes on in the next one, so sideways the texture repeats a row
 * lower, where its edges do not fit anyway.)  Level 0 is only used from
 * close, where the path does not leave rows ZTOPROW and on. */
#define ZLEV 5
#define ZSPAN(l) ((l) == 4 ? 84 : 65)
static u16 *tex[ZLEV];                  /* row 0 */
static const u8 *texmip = zmips;
static u16 texel[32];                   /* for colours * 4, bytes */
static int texlev, texrow;

/* makes n rows of the textures; returns 1 when done */
static int tex_step(int n)
{
    static u8 row[256];
    if (!texel[2]) {
        int c, p;
        for (c = 1; c < 16; c++)
            for (p = 0; p < 4; p++)
                if (c & (1 << p)) texel[c * 2] |= 0xf000 >> (4 * p);
    }
    while (n-- > 0 && texlev < ZLEV) {
        int l = texlev, size = 256 >> l, y;
        if (!tex[l])
            tex[l] = l ? (u16 *)k_alloc_fast((size + 2 * ZSPAN(l)) * size * 2) + ZSPAN(l) * size :
                         (u16 *)k_alloc_fast(ZTEXROWS * 512) - ZTOPROW * 256;
        if (!l) {
            int a;
            y = ZTOPROW + texrow;
            a = (y & 255) * 10 / 11 - 18;
            if (a < 0 || a > 199) a = 0;
            zoom_texels(chunky + (PAD + a) * 320 + 32, tex[0] + y * 256, texel, 256);
            if (++texrow < ZTEXROWS) continue;
        } else {
            u8 *d = row;
            int x;
            for (x = 0; x < size; x += 2) {
                *d++ = *texmip >> 4 << 2;
                *d++ = (*texmip++ & 15) << 2;
            }
            for (y = texrow - size * (ZSPAN(l) / size + 1); y < size + ZSPAN(l); y += size)
                if (y >= -ZSPAN(l))
                    zoom_texels(row, tex[l] + y * size, texel, size);
            if (++texrow < size) continue;
        }
        texrow = 0;
        texlev++;
    }
    return texlev >= ZLEV;
}

static u32 *mk_cop(u32 *c, u8 *s, int npl, int plsize, int xoff, int mod, u16 **cp, int top)
{
    int i;
    *c++ = CMOVE(R_DIWSTRT, 0x2c81);
    *c++ = CMOVE(R_DIWSTOP, 0x2cc1);
    *c++ = CMOVE(R_DDFSTRT, 0x0038);
    *c++ = CMOVE(R_DDFSTOP, 0x00d0);
    *c++ = CMOVE(R_BPL1MOD, mod);
    *c++ = CMOVE(R_BPL2MOD, mod);
    *c++ = CMOVE(R_BPLCON1, 0);
    *c++ = CMOVE(R_BPLCON2, 0);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *cp = (u16 *)c;
    for (i = 0; i < 32; i++)
        *c++ = CMOVE(R_COLOR00 + i * 2, 0);
    for (i = 0; i < npl; i++) {
        u32 a = (u32)s + i * plsize + xoff;
        *c++ = CMOVE(R_BPL1PTH + i * 4, a >> 16);
        *c++ = CMOVE(R_BPL1PTH + i * 4 + 2, a & 0xffff);
    }
    *c++ = CWAIT(top, 0x07);
    *c++ = CMOVE(R_BPLCON0, (npl << 12) | 0x0200);
    return c;
}

static void cop_end(u32 *c)
{
    *c++ = CWAIT_PAL;
    *c++ = CWAIT((LINE0 + 200) & 0xff, 0x07);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    *c++ = CEND;
}

static void set_col(int i, int r, int g, int b)
{
    u16 v = ((r >> 2) << 8) | ((g >> 2) << 4) | (b >> 2);
    colp[0][i * 2 + 1] = v;
    colp[1][i * 2 + 1] = v;
}

/* lens tint fade: x = 0 (only the tint) .. 31 (full) */
static void set_pal(int x)
{
    int i, k;
    for (i = 0; i < 16; i++) {
        const u8 *b = pal + i * 3, *t = pal + 48 + i * 3, *tb = pal + 96 + i * 3;
        int c[3];
        set_col(i, b[0], b[1], b[2]);
        for (k = 0; k < 3; k++)
            if ((c[k] = t[k] - tb[k] * (31 - x) / 31) < 0) c[k] = 0;
        set_col(16 + i, c[0], c[1], c[2]);
    }
}

/* ---- part 1: reveal ----------------------------------------------------- */
static s16 curl[200], curr[200];

static void copy_span(int y, int a, int b)
{
    int p, x;
    if (a < 0) a = 0;
    if (b > 320) b = 320;
    for (x = a & ~7; x < b; x += 8) {
        int lo = x < a ? a - x : 0, hi = x + 8 > b ? b - x : 8;
        u8 m = (0xff >> lo) & (u8)(0xff << (8 - hi));
        for (p = 0; p < 4; p++) {
            u8 *d = scr[0] + p * PL + y * BPR + 4 + (x >> 3);
            *d = (*d & ~m) | (pic[p * 8000 + y * 40 + (x >> 3)] & m);
        }
    }
}

static void reveal(int f)
{
    int y, steps = (f < 80 ? f : 80) * 6;
    for (y = 0; y < 200; y++) {
        s32 st = 170 * 64 + (100 - y) * 50;
        int r = (st + steps * ((19 + y / 5 + 4) & ~7)) >> 6;
        int l = (st - steps * ((19 + (199 - y) / 5 + 4) & ~7)) >> 6;
        if (r > 320) r = 320;
        if (l < 0) l = 0;
        if (r > curr[y]) copy_span(y, curr[y], r);
        if (l < curl[y]) copy_span(y, l, curl[y]);
        curr[y] = r;
        curl[y] = l;
    }
}

/* ---- part 2: lens -------------------------------------------------------- */
static void restore(int b)
{
    int p, w0, w1, h, r0 = old[b].r0, r1 = old[b].r1, ly = old[b].ly, wx;
    if (r1 <= r0) return;
    wx = old[b].lx >> 4;
    w0 = wx < 0 ? 0 : wx;
    w1 = wx + 10 > 19 ? 19 : wx + 10;
    h = r1 - r0;
    for (p = 0; p < 4; p++) {
        k_wait_blitter();
        BLTCON0 = 0x09f0;
        BLTCON1 = 0;
        BLTAFWM = 0xffff;
        BLTALWM = 0xffff;
        BLTAPT = (u32)(pic + p * 8000 + (ly + r0) * 40 + w0 * 2);
        BLTDPT = (u32)(scr[b] + p * PL + (ly + r0) * BPR + 4 + w0 * 2);
        BLTAMOD = 40 - 2 * (w1 - w0 + 1);
        BLTDMOD = BPR - 2 * (w1 - w0 + 1);
        BLTSIZE = (h << 6) | (w1 - w0 + 1);
    }
    k_wait_blitter();
    BLTCON0 = 0x0100;
    BLTDPT = (u32)(scr[b] + 4 * PL + (ly + r0) * BPR + 4 + wx * 2);
    BLTDMOD = BPR - 22;
    BLTSIZE = (h << 6) | 11;
    old[b].r1 = 0;
}

static void draw_lens(int b, int x, int y)
{
    int lx = x - LENSW / 2, ly = y - LENSH / 2;
    int r0 = ly < 0 ? -ly : 0, r1 = 200 - ly > LENSH ? LENSH : 200 - ly;
    int cy0, n, p, k, s, wx;
    restore(b);
    if (r1 <= r0) return;
    cy0 = r0 >> 1;
    n = ((r1 - 1) >> 1) - cy0 + 1;
    /* (the restore blits run meanwhile) */
    lens_run(chunky + (PAD + y) * 320 + x, lcode, lrows + cy0, (u8 *)ltab + 128,
             ltmp + cy0 * 80, n);
    for (p = 0; p < 4; p++) {
        k_wait_blitter();
        BLTCON0 = 0x09f0;
        BLTCON1 = 0;
        BLTAFWM = 0xffff;
        BLTALWM = 0xffff;
        BLTAPT = (u32)(ltmp + cy0 * 80 + p * 2);
        BLTDPT = (u32)(lplan + p * (CROWS * 20) + cy0 * 20);
        BLTAMOD = 6;
        BLTDMOD = 0;
        BLTSIZE = ((n * 10) << 6) | 1;
    }
    s = lx & 15;
    wx = lx >> 4;
    for (p = 0; p < 4; p++)
        for (k = 0; k < 2; k++) {
            int r = r0 + k, cnt = (r1 - r + 1) >> 1;
            u8 *d = scr[b] + p * PL + (ly + r) * BPR + 4 + wx * 2;
            if (cnt <= 0) continue;
            k_wait_blitter();
            BLTCON0 = 0x0fca | (s << 12);
            BLTCON1 = s << 12;
            BLTAPT = (u32)(lmask + r * 11);
            BLTBPT = (u32)(lplan + p * (CROWS * 20) + (r >> 1) * 20);
            BLTCPT = (u32)d;
            BLTDPT = (u32)d;
            BLTAMOD = 22;
            BLTBMOD = -2;
            BLTCMOD = 2 * BPR - 22;
            BLTDMOD = 2 * BPR - 22;
            BLTSIZE = (cnt << 6) | 11;
        }
    {
        u8 *d = scr[b] + 4 * PL + (ly + r0) * BPR + 4 + wx * 2;
        k_wait_blitter();
        BLTCON0 = 0x0bfa | (s << 12);
        BLTCON1 = 0;
        BLTAPT = (u32)(lmask + r0 * 11);
        BLTCPT = (u32)d;
        BLTDPT = (u32)d;
        BLTAMOD = 0;
        BLTCMOD = BPR - 22;
        BLTDMOD = BPR - 22;
        BLTSIZE = ((r1 - r0) << 6) | 11;
    }
    old[b].lx = lx;
    old[b].ly = ly;
    old[b].r0 = r0;
    old[b].r1 = r1;
}

/* ---- part 3: zoomer ------------------------------------------------------ */
static struct { u8 *planes; u32 *cop; u16 *col; } zscr[3];
static u16 *cells[2], *half;            /* the picture in texels; one step on */
static struct blit first[2][4], second[3][4], ready[3];

/* the view of one step of the path, into c */
static void zoom_view(const s16 *p, u16 *c)
{
    static struct zoom_rows z;
    s32 xa = (s32)p[2] << 6, ya = (s32)p[3] << 6;       /* per 2 pixels */
    u32 u = (u32)p[0] << 16, v = (u32)p[1] << 16;
    s32 ru, rv;
    u16 ax = p[2] < 0 ? -p[2] : p[2], ay = p[3] < 0 ? -p[3] : p[3];
    u32 size = mulu16(ax, ax) + mulu16(ay, ay);
    int l = 0, sh;
    /* the texture with less than 1.55 texels per cell */
    while (l < ZLEV - 1 && size > (u32)(1.55 * 1.55 * 512 * 512)) {
        size >>= 2;
        l++;
    }
    xa >>= l;
    ya >>= l;
    if (l) {
        u = (s32)u >> l;
        v = (s32)v >> l;
    }
    sh = 9 - l;
    z.tex = tex[l];
    z.umask = (255 >> l) * 2;
    z.vmask = l ? 255 >> l : 0xffff;
    z.shift = sh;
    /* cell k is at column 2 k + 1 of 160, in the odd rows at 2 k + 2; the
     * offsets are from column 80 */
    {
        u32 du = ya * 2, dv = -xa * 2;
        u32 u0 = ya - 80 * ya, v0 = 80 * xa - xa;
#define TURN(x) ((x) << 16 | (x) >> 16)
        u0 <<= 1; v0 <<= sh; du <<= 1; dv <<= sh;
        zoom_patch(TURN(u0), TURN(v0), TURN(du), TURN(dv), z.umask, (u16)(-1 << sh));
        k_flush_cache();
    }
    /* A row is ZLINES / 2 of the original's 100, which are 307 / 256 as far
     * apart as the columns; the first one is the middle of 1 and the next */
    ru = (xa * 307) >> 8;
    rv = (ya * 307) >> 8;
    z.u = u + 80 * ya + ru / 2 + ru * ZLINES / 4;
    z.v = v - 80 * xa + rv / 2 + rv * ZLINES / 4;
    ru = ru * ZLINES / 2;
    rv = rv * ZLINES / 2;
    z.du1 = ru + ya;
    z.dv1 = rv - xa;
    z.du2 = ru - ya;
    z.dv2 = rv + xa;
    zoom_rows(&z, c, ZROWS);
}

/* the palette, brightened by add, faded to white (0..63) */
static void zoom_pal(int b, int add, int white)
{
    static int la = -1, lw = -1;
    static u16 col[16];
    u16 *d = zscr[b].col;
    int i, k;
    if (add != la || white != lw) {
        const u8 *q = pal;
        la = add;
        lw = white;
        white = white * 65 + 1;                 /* (4096 = 1) */
        for (i = 0; i < 16; i++) {
            u16 c = 0;
            for (k = 0; k < 3; k++) {
                u16 v = *q++ + add;
                if (v > 63) v = 63;
                v += mulu16(63 - v, white) >> 12;
                c = c << 4 | v >> 2;
            }
            col[i] = c;
        }
    }
    for (i = 0; i < 16; i++, d += 2)
        *d = col[i];
}

/* From two words, one after the other, the bits of mask and the others of
 * each: d = a & mask | b >> shift & ~mask, or the other way round, from the
 * end (which shifts to the left) */
static void merge(struct blit *t, const u16 *from, int back, void *to, int n, int shift, u16 mask)
{
    u32 a = (u32)from, b = a + 2, d = (u32)to;
    t->after = -32768;
    t->con0 = 0x0df8;
    t->con1 = shift << 12;
    if (back) {
        t->con1 |= 2;
        mask = ~mask;
        b = a + n * 4 - 4;
        a = b + 2;
        d += n * 2 - 2;
    }
    t->mask = mask;
    t->c = ~mask;
    t->a = a;
    t->b = b;
    t->d = d;
    t->amod = t->bmod = 2;
    t->dmod = 0;
    t->size = (n & 1023) << 6 | 1;
}

static void part3(void)
{
    u32 *c;
    int b, i, r, n, frame;
    u32 t0;
    k_set_copper(k_empty_copper);
    k_waitvbl();
    k_wait_blitter();
    k_free(scr[0]);
    k_free(scr[1]);
    while (!tex_step(64)) ;
    half = k_alloc(160 * ZROWS);
    for (i = 0; i < 2; i++)
        cells[i] = k_alloc(160 * ZROWS);
#define PART (80 * ZROWS / 4)           /* words per blit */
    for (i = 0; i < 2; i++)
        for (r = 0; r < 4; r++)         /* planes 0 and 2, 1 and 3; upper and lower half */
            merge(&first[i][r], cells[i] + (r & 1) * 2 * PART, r >> 1, half + r * PART, PART, 4, 0xf0f0);
    for (i = 0; i < 3; i++) {
        zscr[i].planes = k_alloc(ZPL * 4);
        for (r = 0; r < 4; r++)
            merge(&second[i][r], half + (r & 1) * 2 * PART, r >> 1, zscr[i].planes + r * ZPL, PART, 8, 0xff00);
        c = zscr[i].cop = k_alloc((60 + ZROWS * 8) * 4);
        ready[i].cop = c;
        ready[i].after = -32768;
        c = mk_cop(c, zscr[i].planes, 4, ZPL, 0, -40, &zscr[i].col, ZTOP);
        zscr[i].cop[0] = CMOVE(R_DIWSTRT, 0x2c83);      /* hides the ragged left edge */
        zscr[i].col++;
        for (r = 0; r < ZROWS; r++) {
            int l = ZTOP + r * ZLINES;
            if (r) {
                if (l == 256) *c++ = CWAIT_PAL;
                *c++ = CWAIT(l & 0xff, 0x07);
                *c++ = CMOVE(R_BPLCON1, r & 1 ? 0x22 : 0);
                *c++ = CMOVE(R_BPL1MOD, -40);
                *c++ = CMOVE(R_BPL2MOD, -40);
            }
            l += ZLINES - 1;
            if (l >= 256 && l < 256 + ZLINES - 1) *c++ = CWAIT_PAL;
            *c++ = CWAIT(l & 0xff, 0x07);
            *c++ = CMOVE(R_BPL1MOD, 0);
            *c++ = CMOVE(R_BPL2MOD, 0);
        }
        *c++ = CWAIT((ZTOP + ZROWS * ZLINES) & 0xff, 0x07);
        *c++ = CMOVE(R_BPLCON0, 0x0200);
        *c++ = CEND;
    }
    bq_start();
    t0 = k_frames;
    for (n = b = 0;; n++, b = b == 2 ? 0 : b + 1) {
        /* until the picture before the last one is on the screen */
        while (bq_shown < n - 2)
            ;
        frame = (k_frames - t0) * 7 / 5;
        if (frame >= PATH2N || k_exit() || k_mus_plus() > -4) break;
        zoom_view(path2 + frame * 4, cells[n & 1]);
        if (frame < 16)
            zoom_pal(b, (15 - frame) * 5, 0);
        else if (frame > PATH2N - 128) {
            int a = (frame - (PATH2N - 128)) / 2;
            zoom_pal(b, 0, a > 63 ? 63 : a);
        } else
            zoom_pal(b, 0, 0);
        for (i = 0; i < 4; i++)
            bq_put(&first[n & 1][i]);
        for (i = 0; i < 4; i++)
            bq_put(&second[b][i]);
        ready[b].n = n;
        bq_put(&ready[b]);
        bq_go();
    }
    bq_stop();
    for (i = 0; i < 3; i++)
        for (r = 0; r < 16; r++)
            zscr[i].col[r * 2] = 0xfff;
    k_waitvbl();
}

void part_main(void)
{
    u32 *c;
    int i, b, f;
    u32 t0;
    mk_tabs();
    /* MNTSCRL has faded out: release its memory before allocating */
    k_set_copper(k_empty_copper);
    for (i = 0; i < 2; i++) {
        scr[i] = k_alloc(PL * 5);
        cop[i] = k_alloc(64 * 4);
        c = mk_cop(cop[i], scr[i], 5, PL, 4, BPR - 40, &colp[i], LINE0);
        cop_end(c);
    }
    ltmp = k_alloc(CROWS * 80);
    lplan = k_alloc(CROWS * 80);
    for (i = 0; i < 200; i++)
        curl[i] = curr[i] = (170 * 64 + (100 - i) * 50) >> 6;
    set_pal(31);
    k_set_copper(cop[0]);
    /* part 1: wait for the music, then reveal the picture */
    while (!k_exit() && k_mus_plus() < -6 && !k_mus_after(45, 58)) {
        tex_step(8);
        k_waitvbl();
    }
    k_waitvbl();
    t0 = k_frames;
    while (!k_exit() && (f = (k_frames - t0) * 7 / 5) < 300) {
        if (f <= 81) reveal(f);
        tex_step(8);
        k_waitvbl();
    }
    reveal(80);
    while (!k_exit() && k_mus_plus() < -20 && !k_mus_after(48, 44)) {
        tex_step(8);
        k_waitvbl();
    }
    memcpy(scr[1], scr[0], PL * 5);
    /* part 2: the lens */
    k_waitvbl();
    t0 = k_frames;
    b = 1;
    for (;;) {
        f = (k_frames - t0) * 7 / 5;
        if (f >= PATH1N || k_exit()) break;
        if (f < 96) {
            int a = (f - 32) / 2;
            set_pal(a < 0 ? 0 : a > 31 ? 31 : a);
        }
        draw_lens(b, path1[f * 2], path1[f * 2 + 1]);
        k_wait_blitter();
        k_set_copper(cop[b]);
        k_waitvbl();
        b ^= 1;
    }
    while (!k_exit() && (k_frames - t0) * 7 / 5 < 720)
        k_waitvbl();
    part3();
}
