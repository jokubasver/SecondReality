/*
 * PLZPART - the copper plasma (PLZPART/PLZ.C, ASMYT.ASM, COPPER.ASM).
 *
 * Amiga version: the plasma is a copper chunky screen, 40 cells of 8
 * pixels per line written as 12 bit colours into COLOR00, so the 256
 * colour gradients of the original survive.  The original draws its two
 * plasmas (k and l parameter sets) as a checkerboard of single pixels
 * that the eye blends; here each cell is the average of both.  A row is
 * two lines, the second 4 pixels to the side, which softens the cells.
 * The waves come from two textures that hold a row of the plasma next to
 * each other for all its positions (gendata.py).  Each frame redraws every
 * other row in the list on the screen.
 * Palette changes drop the plasma down the screen (its lines in the copper
 * list move) and fade the next one in, timed by the music as before.
 */
#include "kernel.h"
#include "plz_data.h"

#define LINE0 0x48
#define NLINES 200
#define LSLOT 172                       /* bytes per copper line */
#define PLINES (4 * HALF)               /* plasma lines */
#define PTOP 30                         /* top line of the plasma */
#define HPOS 0x38
#define NCOL 125

struct rows {
    const u8 *k1, *k2, *l1, *l2;
    const u16 *palk, *pall;
    u8 *cop;
    const s16 *tk, *tl;
};
void plz_rows(const struct rows *r);
void plz_tex1(u8 *dst, const u8 *wave, const u16 *off, int cols, int chunks);
void plz_tex2(u8 *dst, const u8 *wave, const u16 *off, int cols, int chunks);
void cube_main(void);

static u8 *lines;                       /* the plasma's lines */
static u8 *tex1, *tex2;
static u16 colk[NCOL], coll[NCOL];      /* half colours for the k and l plasma */

/* plasma parameters (moved every 70 Hz frame by the copper routine) */
static s16 k1 = 3500, k2 = 2300, k3 = 3900, k4 = 3670;
static s16 l1 = 1000, l2 = 2000, l3 = 3000, l4 = 4000;
static s16 ik[4], il[4];
static const s16 inittable[6][8] = {
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670},
    {1000, 2000, 4000, 4000, 1500, 2300, 3900, 1670},
    {3500, 1000, 3000, 1000, 3500, 3300, 2900, 2670},
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670},
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670},
    {1000, 2000, 3000, 4000, 3500, 2300, 3900, 3670}};
static const s32 timetable[6] = {
    64 * 6 * 2 - 45, 64 * 6 * 4 - 45, 64 * 6 * 5 - 45, 64 * 6 * 6 - 45, 64 * 6 * 7 + 90, 0};

/* copper "drop" and palette fade state (COPPER.ASM do_drop) */
static int cop_drop, top = PTOP, curpal, newpal;
static const u8 *fadesrc;
static int fade;                        /* steps done */
static int fadeneg;                     /* first palette: fades from white */

static void set_colours(void)
{
    static u16 half[64], half2[64];
    const u8 *p = fadesrc;
    int i;
    /* half of the 6 bit colours in 4 bits, one table rounded down and the
     * other to the nearest, so that the sum reaches 15 */
    for (i = 0; i < 64; i++) {
        int v = fadeneg ? 63 - (muls16(63 - i, fade) >> 7) : muls16(i, fade) >> 5;
        half[i] = v >> 3;
        half2[i] = (v + 4) >> 3;
    }
    /* (the waves' sum is even) */
    for (i = 0; i < NCOL; i++, p += 6) {
        colk[i] = (half[p[0]] << 4 | half[p[1]]) << 4 | half[p[2]];
        coll[i] = (half2[p[0]] << 4 | half2[p[1]]) << 4 | half2[p[2]];
    }
}

/* one 70 Hz frame of the copper interrupt */
static void tick70(void)
{
    k1 = (k1 - 3) & 4095; k2 = (k2 - 2) & 4095; k3 = (k3 + 1) & 4095; k4 = (k4 + 2) & 4095;
    l1 = (l1 - 1) & 4095; l2 = (l2 - 2) & 4095; l3 = (l3 + 2) & 4095; l4 = (l4 + 3) & 4095;
    top = PTOP;
    if (!cop_drop) return;
    cop_drop++;
    if (cop_drop <= 64) {
        int c = cop_drop;
        top = (c * c / 4 * 43 / 128 + 60) / 2;
        return;
    }
    if (cop_drop == 65) {
        top = NLINES;                   /* hidden for a frame */
        k1 = ik[0]; k2 = ik[1]; k3 = ik[2]; k4 = ik[3];
        l1 = il[0]; l2 = il[1]; l3 = il[2]; l4 = il[3];
        fadesrc = plzpal + 768 * curpal++;
        fadeneg = 0;
        fade = 0;
        newpal = 1;
        return;
    }
    /* 32 steps, or 128 for the first palette (which starts at 128) */
    fade++;
    newpal = 1;
    if (fade == (fadeneg ? 128 : 32)) cop_drop = 0;
}

/* every other row, from the first or the second on; y = line of the
 * original (280 lines), sampled in the middle of the two staggered cells
 * (column 2x + 1.5 of the original) */
static const u8 *row1(int c1, int c2, int y)
{
    int R = c2 + y + 320 - 6, b = R >> 3, a = (c1 + 60 + 10 * (8 * b + 4)) >> 4;
    /* row n of the texture is for a = 5n (mod 256) */
    return tex1 + mulu16((a * 205) & 255, STRIDE1) + HALF + (-b & 511);
}

static const u8 *row2(int c3, int y)
{
    return tex2 + mulu16(((c3 + 2 * y + 320 - 6) >> 4) & 255, STRIDE2);
}

static void draw(int half)
{
    static struct rows r;
    int y = 4 * half + 1;
    r.k1 = row1(k1, k2, y);
    r.k2 = row2(k3, y);
    r.tk = at2 + (((k4 + y + 72) & 4095) >> 3);
    r.l1 = row1(l1, l2, y);
    r.l2 = row2(l3, y);
    r.tl = at2 + (((l4 + y + 72) & 4095) >> 3);
    r.palk = colk;
    r.pall = coll;
    r.cop = lines + 2 * half * LSLOT;
    plz_rows(&r);
}

/* the plasma's first line on the screen (0..199 are shown) */
static void place(int y)
{
    static int old = NLINES;
    int i, l, d = y - old;
    u8 *p = lines;
    for (i = 0; i < PLINES; i++, p += LSLOT)
        *p += d;                        /* the line it waits for */
    /* after line 255 the copper must wait for its end, after 199 is the end */
    for (i = 0; i < 2; i++) {
        l = 255 - LINE0 - old;
        if (l >= 0 && l < PLINES) *(u32 *)(lines + l * LSLOT + LSLOT - 4) = i ? CWAIT_PAL : CMOVE(0x1fe, 0);
        l = NLINES - 1 - old;
        if (l >= 0 && l < PLINES) *(u32 *)(lines + l * LSLOT + LSLOT - 4) = i ? CEND : CMOVE(0x1fe, 0);
        old = y;
    }
}

void part_main(void)
{
    u32 *cop, *c, *hdr;
    int i, x, ttptr = 0, half = 0, shown;
    u32 t0, ph = 0;
    u16 bg = 0xfff;                     /* palette colour 0: around the plasma */
    cop = c = k_alloc(16 * 4 + PLINES * LSLOT);
    *c++ = CMOVE(R_BPLCON0, 0x0200);
    hdr = c;
    *c++ = CMOVE(R_COLOR00, bg);
    /* (the lines are moved while it waits here) */
    *c++ = CWAIT(LINE0 + PTOP - 1, 0x06);
    lines = (u8 *)c;
    for (i = 0; i < PLINES; i++) {
        *c++ = CWAIT((LINE0 + NLINES + i) & 0xff, HPOS + (i & 1) * 2);
        for (x = 0; x < 41; x++)        /* (the last: around the plasma) */
            *c++ = CMOVE(R_COLOR00, bg);
        *c++ = CMOVE(0x1fe, 0);
    }
    *c++ = CEND;
    place(shown = top);
    for (i = 0; i < 4; i++) {
        ik[i] = inittable[0][4 + i];
        il[i] = inittable[0][i];
    }
    /* the zoomer ended on white */
    fadesrc = plzpal;
    fadeneg = 1;
    set_colours();
    k_set_copper(cop);
    k_waitvbl();
#ifndef CUBE_ONLY
    tex1 = k_alloc(XROWS1 * STRIDE1);
    tex2 = k_alloc(XROWS2 * STRIDE2);
    plz_tex1(tex1, wave, off1, STRIDE1, XROWS1 / 16);
    plz_tex2(tex2, wave, off2, STRIDE2, XROWS2 / 16);
#endif
    while (!k_exit() && k_mus_plus() < 0 && !k_mus_after(62, 0))
        k_waitvbl();
    k_mus_frame = 0;
    /* first palette: from white (the 6 bit wrap of the original) */
    cop_drop = 128;
    curpal = 1;
    t0 = k_frames;
    for (;;) {
        u32 now, f = k_frames;
#ifdef CUBE_ONLY
        break;                          /* test builds: XDEFS=CUBE_ONLY */
#endif
        if (k_exit()) break;
        if (k_mus_frame > timetable[ttptr]) {
            cop_drop = 1;
            ttptr++;
            for (i = 0; i < 4; i++) {
                il[i] = inittable[ttptr][i];
                ik[i] = inittable[ttptr][4 + i];
            }
        }
        /* advance the 70 Hz copper routine */
        now = (f - t0) * 7 / 5;
        while (ph < now) {
            tick70();
            ph++;
        }
        if (curpal == 5) break;
        if (top != shown)
            place(shown = top);
        if (newpal) {
            newpal = 0;
            set_colours();
            if (colk[0] + coll[0] != bg) {
                u8 *p = lines + 41 * 4 + 2;
                bg = colk[0] + coll[0];
                *hdr = CMOVE(R_COLOR00, bg);
                for (i = 0; i < PLINES; i++, p += LSLOT)
                    *(u16 *)p = bg;
            }
        }
        draw(half);
        half ^= 1;
        /* (a late half is no reason to wait for another frame) */
        if (k_frames == f || shown != PTOP)
            k_waitvbl();
#ifdef FPSSTAT
        else
            k_stat(1);
#endif
    }
    k_set_copper(k_empty_copper);
    k_waitvbl();
#ifndef CUBE_ONLY
    k_free(tex1);
    k_free(tex2);
#endif
    k_free(cop);
    cube_main();
}
